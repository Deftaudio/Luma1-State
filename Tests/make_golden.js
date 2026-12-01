// Writes Tests/golden.json: SysEx built by Luma.tools' own JavaScript (codecs.mjs pack_sysex, luma_midi.js
// lumaSampleMessage / sendSysexToLuma), for the C++ tests to compare byte for byte.
//   node Tests/make_golden.js ../luma-tools-main/public/luma1/js > Tests/golden.json
const fs = require('fs'), path = require('path'), vm = require('vm');
const dir = process.argv[2] || path.join(__dirname, '../../luma-tools-main/public/luma1/js');
const src = f => fs.readFileSync(path.join(dir, f), 'utf8');
const fn = (text, name) => {
  const start = text.indexOf(`function ${name}(`);
  if (start < 0) throw new Error(`${name} not found`);
  let i = text.indexOf('{', start), depth = 0;
  for (; i < text.length; i++) { if (text[i] === '{') depth++; else if (text[i] === '}' && --depth === 0) break; }
  return text.slice(start, i + 1);
};
const constLine = (text, name) => text.match(new RegExp(`const ${name}\\s*=[^;]*;`))[0];

const midi = src('luma_midi.js'), core = src('luma_core.js'), audio = src('luma_audio.js'), codecs = src('codecs.mjs');
const ctx = { current_mode: 'luma1', midiOut: null, throttle_midi_send_ms: 0, sent: [] };
vm.createContext(ctx);
vm.runInContext([
  ...['CMD_SAMPLE', 'CMD_SAMPLE_BANK', 'CMD_RAM_BANK', 'CMD_UTIL', 'CMD_REQUEST', 'DRUM_TOM', 'DRUM_CONGA'].map(n => constLine(core, n)),
  constLine(midi, 'LUMA_SYSEX_HEADER'),
  fn(codecs, 'pack_sysex'), fn(audio, 'getMaxSampleSize'), fn(audio, 'getSlotMaxSize'),
  fn(midi, 'lumaSizeClass'), fn(midi, 'lumaSampleSysexBody'), fn(midi, 'lumaSampleMessage'), fn(midi, 'sendSysexToLuma'),
  'midiOut = { send: m => sent.push(Array.from(m)) };',
].join('\n'), ctx);

const hex = a => Buffer.from(a).toString('hex');
let seed = 12345;
const rnd = n => Array.from({ length: n }, () => (seed = (seed * 1103515245 + 12345) & 0x7fffffff) & 0xff);

const out = { samples: [], headers: [] };
// lengths around the size classes, multiples of 7 and the limits
const lengths = [1, 2, 3, 100, 2045, 2046, 2047, 2048, 2049, 4090, 4096, 4097, 8192, 8193, 16380, 16384, 16385, 20000, 32760, 32767, 32768, 33000];
for (const n of lengths) for (const slot of [0, 2, 6, 7]) {
  const data = rnd(n), name = `S${slot}_${n}`;
  const { sysx, seen } = vm.runInContext(`lumaSampleMessage(${JSON.stringify([...name].map(c => c.charCodeAt(0)))}, 255, ${slot}, ${JSON.stringify(data)}, ${n})`, ctx);
  out.samples.push({ slot, name, data: hex(data), seen, sysex: hex(sysx) });
}
// a header-only request and a header + 8 KB RAM image, through sendSysexToLuma
const req = new Array(32).fill(0); req[0] = 0x0a; req[25] = 255;
const ram = [0x02, ...[...'PATTRN'].map(c => c.charCodeAt(0))]; while (ram.length < 32) ram.push(0); ram[25] = 255; ram.push(...rnd(8192));
for (const payload of [req, ram]) {
  ctx.sent.length = 0;
  vm.runInContext(`sendSysexToLuma(${JSON.stringify(payload)})`, ctx);
  out.headers.push({ payload: hex(payload), sysex: hex(ctx.sent[0]) });
}
process.stdout.write(JSON.stringify(out));
