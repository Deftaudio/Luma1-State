#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"

class LumaStateEditor : public juce::AudioProcessorEditor,
                        private juce::ChangeListener,
                        private juce::Timer
{
public:
    explicit LumaStateEditor (LumaStateProcessor&);
    ~LumaStateEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;   // the MIDI port list
    void refresh();
    void refreshPorts();
    void askThen (const juce::String& title, const juce::String& message, const juce::String& button, std::function<void()>);

    LumaStateProcessor& proc;

    juce::Label title, portLabel, statusLabel;
    juce::ComboBox port;
    juce::TextButton saveButton { "Save from Luma-1" }, restoreButton { "Restore to Luma-1" }, cancelButton { "Stop" };
    juce::ToggleButton restoreSounds { "Sounds" }, restorePatterns { "Patterns" };
    double progress = 0;
    juce::ProgressBar progressBar { progress };
    juce::TextEditor summary;

    juce::StringArray ports;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LumaStateEditor)
};
