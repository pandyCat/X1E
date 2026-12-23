import createEmulator from './x1e.js';

const status = document.querySelector('#status');
const canvas = document.querySelector('#screen');
const display = canvas.getContext('2d', { alpha: false });
const frameDuration = 1000 / 60;
// Match the Windows gamepad mapping. X1 trigger 2 is A and trigger 1 is B.
const buttons = { ArrowLeft: 0x04, ArrowRight: 0x08, KeyZ: 0x40, KeyX: 0x20 };
const pressed = new Set();
const pointers = new Map();

let emulator;
let image;
let previousTime;
let elapsed = 0;
let audio;
let nextAudioTime = 0;
let bootTime;

function emulatorError() {
  return new Error(emulator.UTF8ToString(emulator._x1_error()));
}

function boot(disk) {
  const address = emulator._malloc(disk.length);
  if (!address) throw new Error('メモリを確保できませんでした。');
  try {
    emulator.HEAPU8.set(disk, address);
    if (!emulator._x1_start(address, disk.length)) throw emulatorError();
  } finally {
    emulator._free(address);
  }
}

async function loadDisk() {
  const response = await fetch('./Isana-X1.d88');
  if (!response.ok) throw new Error(`Isana-X1.d88 を読み込めませんでした（HTTP ${response.status}）。`);
  return new Uint8Array(await response.arrayBuffer());
}

async function resumeAudio() {
  try {
    audio ??= new AudioContext({ latencyHint: 'interactive' });
    if (audio.state !== 'running') await audio.resume();
    emulator?._x1_enable_audio();
  } catch {
    // The game can run with sound off when Web Audio is unavailable.
  }
}

function playSamples() {
  const count = emulator._x1_audio_length();
  if (!count || audio?.state !== 'running') return;

  const now = audio.currentTime;
  if (nextAudioTime > now + 0.12) return;
  if (nextAudioTime < now) nextAudioTime = now + 0.035;

  const offset = emulator._x1_audio_samples() / Int16Array.BYTES_PER_ELEMENT;
  const samples = emulator.HEAP16.subarray(offset, offset + count);
  const buffer = audio.createBuffer(1, count, emulator._x1_audio_rate());
  const channel = buffer.getChannelData(0);
  for (let i = 0; i < count; i++) channel[i] = samples[i] / 32768;
  const source = audio.createBufferSource();
  source.buffer = buffer;
  source.connect(audio.destination);
  source.start(nextAudioTime);
  nextAudioTime += buffer.duration;
}

function drawFrame() {
  const width = emulator._x1_frame_width();
  const height = emulator._x1_frame_height();
  if (!image || image.width !== width || image.height !== height) {
    canvas.width = width;
    canvas.height = height;
    image = display.createImageData(width, height);
  }
  const offset = emulator._x1_frame_pixels();
  image.data.set(emulator.HEAPU8.subarray(offset, offset + image.data.length));
  display.putImageData(image, 0, 0);
}

function animate(now) {
  if (previousTime !== undefined) elapsed = Math.min(100, elapsed + Math.max(0, now - previousTime));
  previousTime = now;
  const frames = Math.floor(elapsed / frameDuration);
  try {
    if (frames) {
      elapsed -= frames * frameDuration;
      let joystick = 0;
      for (const key of pressed) joystick |= buttons[key];
      for (const key of pointers.values()) joystick |= buttons[key];
      if (!emulator._x1_step(frames, joystick)) throw emulatorError();
      drawFrame();
      playSamples();
      if (bootTime !== undefined && emulator._x1_program_started()) {
        status.textContent = '';
        bootTime = undefined;
      } else if (bootTime !== undefined && now - bootTime > 15000) {
        status.textContent = 'FD0から起動できませんでした。';
        bootTime = undefined;
      }
    }
    requestAnimationFrame(animate);
  } catch (error) {
    status.textContent = `実行エラー ${error.message}`;
  }
}

async function launch() {
  try {
    const [module, media] = await Promise.all([createEmulator(), loadDisk()]);
    emulator = module;
    boot(media);
    if (audio?.state === 'running') emulator._x1_enable_audio();
    pressed.clear();
    pointers.clear();
    bootTime = performance.now();
    requestAnimationFrame(animate);
  } catch (error) {
    status.textContent = `起動エラー ${error.message}`;
  }
}

document.addEventListener('keydown', (event) => {
  if (!Object.hasOwn(buttons, event.code)) return;
  event.preventDefault();
  if (!event.repeat) void resumeAudio();
  pressed.add(event.code);
});
document.addEventListener('keyup', (event) => pressed.delete(event.code));
window.addEventListener('blur', () => {
  pressed.clear();
  pointers.clear();
});
for (const button of document.querySelectorAll('.pad button')) {
  button.addEventListener('pointerdown', (event) => {
    if (event.button !== 0) return;
    event.preventDefault();
    button.setPointerCapture(event.pointerId);
    pointers.set(event.pointerId, button.dataset.key);
    void resumeAudio();
  });
  button.addEventListener('lostpointercapture', (event) => pointers.delete(event.pointerId));
  button.addEventListener('keydown', (event) => {
    if (event.key !== 'Enter' && event.key !== ' ') return;
    event.preventDefault();
    pressed.add(button.dataset.key);
    if (!event.repeat) void resumeAudio();
  });
  button.addEventListener('keyup', (event) => {
    if (event.key === 'Enter' || event.key === ' ') pressed.delete(button.dataset.key);
  });
  button.addEventListener('blur', () => pressed.delete(button.dataset.key));
}
document.addEventListener('visibilitychange', () => {
  pressed.clear();
  pointers.clear();
  previousTime = undefined;
  elapsed = 0;
});

void launch();
