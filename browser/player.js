import createEmulator from './x1e.js';

const frameDuration = 1000 / 60;
// Match the Windows gamepad mapping. X1 trigger 2 is A and trigger 1 is B.
const buttons = { ArrowUp: 0x01, ArrowDown: 0x02, ArrowLeft: 0x04, ArrowRight: 0x08, KeyZ: 0x40, KeyX: 0x20 };
export const mediaType = { d88: 1, '2d': 2, tap: 3 };
export const machineModel = { x1ck: 0, turbo30: 1 };

export function createPlayer(canvas, showStatus, showFastLoad) {
  const display = canvas.getContext('2d', { alpha: false });
  const joystick = new Map();
  let emulator;
  let animation;
  let image;
  let previousTime;
  let elapsed = 0;
  let bootFrames;
  let bootDevice;
  let audio;
  let playback;
  let nextAudioTime = 0;
  let fastDisk = false;
  let fastTape = false;
  let accelerating = false;

  function emulatorError() {
    return new Error(emulator.UTF8ToString(emulator._x1_error()));
  }

  function mount(slots, model) {
    const args = [];
    try {
      for (const media of slots) {
        if (!media) {
          args.push([0, 0, 0]);
          continue;
        }
        const address = emulator._malloc(Math.max(1, media.bytes.length));
        if (!address) throw new Error('メモリを確保できませんでした。');
        args.push([address, media.bytes.length, media.type]);
        emulator.HEAPU8.set(media.bytes, address);
      }
      const started = slots.length === 1
        ? emulator._x1_start(args[0][0], args[0][1])
        : emulator._x1_start_media(model, ...args.flat());
      if (!started) throw emulatorError();
    } finally {
      for (const [address] of args) if (address) emulator._free(address);
    }
  }

  async function resumeAudio() {
    try {
      audio ??= new AudioContext({ latencyHint: 'interactive' });
      if (audio.state !== 'running') await audio.resume();
      if (!playback) resetAudioQueue();
      emulator?._x1_enable_audio();
    } catch {
      // The guest can still run when Web Audio is unavailable.
    }
  }

  function resetAudioQueue() {
    if (!audio) return;
    playback?.disconnect();
    playback = audio.createGain();
    playback.connect(audio.destination);
    nextAudioTime = 0;
  }

  function playSamples() {
    const count = emulator._x1_audio_length();
    if (!count || audio?.state !== 'running' || !playback) return;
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
    source.connect(playback);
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
        let mask = 0;
        for (const key of joystick.values()) mask |= buttons[key];
        const result = emulator._x1_step_with_fast_load
          ? emulator._x1_step_with_fast_load(frames, mask, fastDisk, fastTape)
          : emulator._x1_step(frames, mask);
        if (!result) throw emulatorError();
        const accelerated = result === 2;
        if (accelerated !== accelerating) {
          accelerating = accelerated;
          resetAudioQueue();
          showFastLoad?.(accelerating);
        }
        drawFrame();
        playSamples();
        if (bootFrames !== undefined) {
          bootFrames += frames;
          if (emulator._x1_program_started()) {
            showStatus(bootDevice ? `${bootDevice}から起動しました。` : '');
            bootFrames = undefined;
          } else if (bootDevice !== 'CMT' && bootFrames >= 900) {
            showStatus(`${bootDevice ?? 'FD0'}から起動できませんでした。`);
            bootFrames = undefined;
          }
        }
      }
      animation = requestAnimationFrame(animate);
    } catch (error) {
      showFastLoad?.(false);
      showStatus(`実行エラー ${error.message}`);
    }
  }

  document.addEventListener('visibilitychange', () => {
    previousTime = undefined;
    elapsed = 0;
    resetAudioQueue();
  });

  return {
    async boot(slots, device, model = machineModel.x1ck) {
      emulator ??= await createEmulator();
      mount(slots, model);
      cancelAnimationFrame(animation);
      joystick.clear();
      previousTime = undefined;
      elapsed = 0;
      bootFrames = 0;
      bootDevice = device;
      accelerating = false;
      showFastLoad?.(false);
      resetAudioQueue();
      if (audio?.state === 'running') emulator._x1_enable_audio();
      animation = requestAnimationFrame(animate);
    },
    setFastLoad(disk, tape) {
      fastDisk = disk;
      fastTape = tape;
    },
    resumeAudio,
    pressJoystick(source, code) { joystick.set(source, code); },
    releaseJoystick(source) { joystick.delete(source); },
    clearJoystick() { joystick.clear(); },
    key(code, keypad = false) { emulator?._x1_key?.(code, keypad); },
    functionKey(number) { emulator?._x1_function_key?.(number); },
  };
}

export function bindJoystick(player, pad, keyboard, keyboardEnabled = () => true) {
  keyboard.addEventListener('keydown', (event) => {
    if (!keyboardEnabled() || !Object.hasOwn(buttons, event.code) || event.ctrlKey || event.metaKey || event.altKey) return;
    event.preventDefault();
    if (!event.repeat) void player.resumeAudio();
    player.pressJoystick(event.code, event.code);
  });
  keyboard.addEventListener('keyup', (event) => player.releaseJoystick(event.code));
  keyboard.addEventListener('blur', () => player.clearJoystick());
  window.addEventListener('blur', () => player.clearJoystick());
  document.addEventListener('visibilitychange', () => player.clearJoystick());

  for (const button of pad.querySelectorAll('button[data-key]')) {
    button.addEventListener('pointerdown', (event) => {
      if (event.button !== 0) return;
      event.preventDefault();
      button.setPointerCapture(event.pointerId);
      player.pressJoystick(event.pointerId, button.dataset.key);
      void player.resumeAudio();
    });
    button.addEventListener('lostpointercapture', (event) => player.releaseJoystick(event.pointerId));
    button.addEventListener('keydown', (event) => {
      if (event.key !== 'Enter' && event.key !== ' ') return;
      event.preventDefault();
      player.pressJoystick(button, button.dataset.key);
      if (!event.repeat) void player.resumeAudio();
    });
    button.addEventListener('keyup', (event) => {
      if (event.key === 'Enter' || event.key === ' ') player.releaseJoystick(button);
    });
    button.addEventListener('blur', () => player.releaseJoystick(button));
  }
}
