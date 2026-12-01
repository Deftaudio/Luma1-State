#include "PluginEditor.h"

namespace
{
const juce::Colour bg (0xff1e1e1e), panel (0xff262626), text (0xffdddddd), dim (0xff999999),
    accent (0xff5a9bd8), bad (0xffff8a8a), good (0xff9dd99d);

juce::String nn (int n) { return juce::String (n).paddedLeft ('0', 2); }

juce::String sizeText (size_t bytes)
{
    return bytes % 1024 == 0 ? juce::String ((int) (bytes / 1024)) + " KB" : juce::String ((int) bytes) + " B";
}
}

LumaStateEditor::LumaStateEditor (LumaStateProcessor& p) : AudioProcessorEditor (p), proc (p)
{
    title.setText ("Luma-1 State", juce::dontSendNotification);
    title.setFont (juce::FontOptions (20.0f, juce::Font::bold));
    title.setColour (juce::Label::textColourId, text);
    addAndMakeVisible (title);

    portLabel.setText ("MIDI port", juce::dontSendNotification);
    portLabel.setColour (juce::Label::textColourId, dim);
    addAndMakeVisible (portLabel);
    port.setTextWhenNothingSelected ("Choose the Luma-1's port");
    port.setTextWhenNoChoicesAvailable ("No MIDI ports: connect the Luma-1");
    port.onChange = [this]
    {
        if (port.getSelectedId() > 0) proc.setMidiPort (port.getText());
    };
    addAndMakeVisible (port);

    saveButton.setTooltip ("Read the Luma-1's sounds, patterns and current pattern into this project");
    saveButton.onClick = [this]
    {
        const auto st = proc.getState();
        if (st.snapshot.isEmpty()) { proc.startSave(); return; }
        askThen ("Save from Luma-1",
                 "Replace the state saved " + st.snapshot.savedAt.formatted ("%d %b %Y %H:%M")
                     + " in this project with what's on the Luma-1 now?",
                 "Save", [this] { proc.startSave(); });
    };
    addAndMakeVisible (saveButton);

    restoreButton.setTooltip ("Send the saved sounds and patterns to the Luma-1, and select the saved pattern");
    restoreButton.onClick = [this]
    {
        const auto st = proc.getState();
        juce::StringArray what;
        if (st.restoreSounds && st.snapshot.hasSounds()) what.add ("sounds");
        if (st.restorePatterns && st.snapshot.hasRam()) what.add ("patterns and chains");
        askThen ("Restore to Luma-1",
                 "Replace the Luma-1's " + what.joinIntoString (" and ") + " with the ones saved in this project?\n\n"
                     "Its SD card banks are not changed.",
                 "Restore", [this] { proc.startRestore(); });
    };
    addAndMakeVisible (restoreButton);

    cancelButton.onClick = [this] { proc.cancel(); };
    addChildComponent (cancelButton);

    for (auto* t : { &restoreSounds, &restorePatterns })
    {
        t->setColour (juce::ToggleButton::textColourId, text);
        t->onClick = [this] { proc.setRestoreOptions (restoreSounds.getToggleState(), restorePatterns.getToggleState()); };
        addAndMakeVisible (*t);
    }
    restoreSounds.setTooltip ("Restore the 10 sounds (the active voice bank)");
    restorePatterns.setTooltip ("Restore the pattern RAM (patterns and chains), then select the saved pattern");

    progressBar.setColour (juce::ProgressBar::foregroundColourId, accent);
    progressBar.setPercentageDisplay (false);
    addAndMakeVisible (progressBar);

    statusLabel.setColour (juce::Label::textColourId, dim);
    statusLabel.setJustificationType (juce::Justification::topLeft);
    statusLabel.setMinimumHorizontalScale (1.0f);
    addAndMakeVisible (statusLabel);

    summary.setMultiLine (true);
    summary.setReadOnly (true);
    summary.setCaretVisible (false);
    summary.setScrollbarsShown (true);
    summary.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::plain));
    summary.setColour (juce::TextEditor::backgroundColourId, panel);
    summary.setColour (juce::TextEditor::textColourId, text);
    summary.setColour (juce::TextEditor::outlineColourId, juce::Colour (0xff3a3a3a));
    addAndMakeVisible (summary);

    setSize (560, 440);
    setResizable (true, true);
    setResizeLimits (440, 360, 1200, 1000);

    proc.addChangeListener (this);
    refreshPorts();
    refresh();
    startTimer (2000);
}

LumaStateEditor::~LumaStateEditor()
{
    proc.removeChangeListener (this);
}

void LumaStateEditor::paint (juce::Graphics& g)
{
    g.fillAll (bg);
    g.setColour (dim);
    g.setFont (juce::FontOptions (12.0f));
    g.drawText ("Saves the Luma-1 inside this project. Restore sends it back.", 16, 40, getWidth() - 32, 16, juce::Justification::left);
    g.setFont (juce::FontOptions (13.0f));
    g.drawText ("Restore:", 16, restoreSounds.getY(), 60, restoreSounds.getHeight(), juce::Justification::centredLeft);
}

void LumaStateEditor::resized()
{
    auto r = getLocalBounds().reduced (16);
    title.setBounds (r.removeFromTop (24).withTrimmedLeft (-4));
    r.removeFromTop (24);

    auto row = r.removeFromTop (28);
    portLabel.setBounds (row.removeFromLeft (72));
    port.setBounds (row);
    r.removeFromTop (12);

    row = r.removeFromTop (32);
    const int w = (row.getWidth() - 8) / 2;
    saveButton.setBounds (row.removeFromLeft (w));
    row.removeFromLeft (8);
    restoreButton.setBounds (row);
    r.removeFromTop (6);

    row = r.removeFromTop (22);
    row.removeFromLeft (64);
    restoreSounds.setBounds (row.removeFromLeft (90));
    restorePatterns.setBounds (row.removeFromLeft (100));
    cancelButton.setBounds (row.removeFromRight (80));
    r.removeFromTop (10);

    progressBar.setBounds (r.removeFromTop (8));
    r.removeFromTop (6);
    statusLabel.setBounds (r.removeFromTop (48));
    r.removeFromTop (6);
    summary.setBounds (r);
}

void LumaStateEditor::changeListenerCallback (juce::ChangeBroadcaster*) { refresh(); }

void LumaStateEditor::timerCallback() { refreshPorts(); }

void LumaStateEditor::refreshPorts()
{
    const auto now = LumaStateProcessor::availablePorts();
    const auto wanted = proc.getState().midiPort;
    auto list = now;
    if (wanted.isNotEmpty() && ! list.contains (wanted)) list.add (wanted);   // saved port, not plugged in
    if (list == ports && port.getText() == wanted) return;
    ports = list;
    port.clear (juce::dontSendNotification);
    for (int i = 0; i < ports.size(); ++i)
        port.addItem (ports[i] + (now.contains (ports[i]) ? juce::String() : "  (not connected)"), i + 1);
    const int idx = ports.indexOf (wanted);
    if (idx >= 0) port.setSelectedId (idx + 1, juce::dontSendNotification);
}

void LumaStateEditor::refresh()
{
    const auto st = proc.getState();
    const auto s = proc.getStatus();

    restoreSounds.setToggleState (st.restoreSounds, juce::dontSendNotification);
    restorePatterns.setToggleState (st.restorePatterns, juce::dontSendNotification);

    const bool canRestore = ! st.snapshot.isEmpty()
                            && ((st.restoreSounds && st.snapshot.hasSounds()) || (st.restorePatterns && st.snapshot.hasRam()));
    saveButton.setEnabled (! s.busy);
    restoreButton.setEnabled (! s.busy && canRestore);
    port.setEnabled (! s.busy);
    restoreSounds.setEnabled (! s.busy);
    restorePatterns.setEnabled (! s.busy);
    cancelButton.setVisible (s.busy);

    progress = s.busy || s.progress > 0 ? (double) s.progress : 0.0;
    progressBar.setVisible (s.busy || s.progress > 0);

    auto msg = s.message;
    if (! s.warnings.isEmpty()) msg += "\n" + s.warnings.joinIntoString ("\n");
    if (msg.isEmpty())
        msg = st.snapshot.isEmpty() ? "Nothing saved in this project yet. Press Save from Luma-1."
                                    : "Press Restore to send the saved state to the Luma-1.";
    statusLabel.setText (msg, juce::dontSendNotification);
    statusLabel.setColour (juce::Label::textColourId, s.error ? bad : (! s.busy && s.progress >= 1.0f && s.warnings.isEmpty() ? good : dim));

    // What's saved in the project
    juce::String t;
    const auto& snap = st.snapshot;
    if (snap.isEmpty())
        t = "(nothing saved yet)";
    else
    {
        t << "Saved      " << snap.savedAt.formatted ("%d %b %Y %H:%M") << (snap.firmware.isNotEmpty() ? "  (firmware " + snap.firmware + ")" : juce::String()) << "\n";
        if (snap.hasRam())
        {
            const int pat = snap.currentPattern();
            t << "Patterns   " << (snap.ramName.isNotEmpty() ? snap.ramName : juce::String ("(no name)"))
              << "  -  pattern " << (pat >= 0 ? nn (pat) : juce::String ("?")) << "\n";
        }
        t << "Sounds     " << (snap.voiceBankName.isNotEmpty() ? snap.voiceBankName : juce::String ("(no bank name)")) << "\n";
        for (int i = 0; i < luma::kNumSlots; ++i)
        {
            const auto& snd = snap.sounds[(size_t) i];
            t << "  " << juce::String (luma::slotNames()[(size_t) i]).paddedRight (' ', 9)
              << (snd.present() ? (snd.name.isNotEmpty() ? snd.name : juce::String ("(no name)")).paddedRight (' ', 24) + "  " + sizeText (snd.data.getSize())
                                : juce::String ("-"))
              << "\n";
        }
    }
    if (summary.getText() != t) summary.setText (t, false);
}

void LumaStateEditor::askThen (const juce::String& titleText, const juce::String& message, const juce::String& button, std::function<void()> then)
{
    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, titleText, message, button, "Cancel", this,
                                        juce::ModalCallbackFunction::create ([then] (int result) { if (result == 1) then(); }));
}
