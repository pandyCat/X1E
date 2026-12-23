import { createPlayer, bindJoystick, machineModel, mediaType } from './player.js';

const form = document.querySelector('form');
const slots = [document.querySelector('#disk'), document.querySelector('#media2')];
const start = document.querySelector('#boot');
const status = document.querySelector('#status');
const screen = document.querySelector('#screen');
const modelPicker = document.querySelector('#model');
const mediaDevices = form.querySelectorAll('.media-device');
const mode = document.querySelector('#mode');
const joystickHelp = document.querySelector('#joystick-help');
const keyboardHelp = document.querySelector('#keyboard-help');
const fastDisk = document.querySelector('#fast-disk');
const fastTape = document.querySelector('#fast-tape');
const fastStatus = document.querySelector('#fast-status');
const player = createPlayer(screen, (message) => { status.textContent = message; },
  (active) => { fastStatus.hidden = !active; });
const joystickMode = () => mode.value === 'joystick';
const joystickKeys = new Set(['ArrowUp', 'ArrowDown', 'ArrowLeft', 'ArrowRight', 'KeyZ', 'KeyX']);
const special = { ArrowRight: 0x1c, ArrowLeft: 0x1d, ArrowUp: 0x1e, ArrowDown: 0x1f, Enter: 13, Escape: 27, Backspace: 8 };
const held = new Map();

bindJoystick(player, document.querySelector('.pad'), screen, joystickMode);

function updateFastLoad() {
  player.setFastLoad(fastDisk.checked, fastTape.checked);
}

fastDisk.addEventListener('change', updateFastLoad);
fastTape.addEventListener('change', updateFastLoad);
updateFastLoad();

function updateMediaPickers() {
  const supportsTape = modelPicker.value === 'x1ck';
  slots.forEach((slot, index) => {
    slot.accept = supportsTape ? '.d88,.2d,.tap' : '.d88,.2d';
    mediaDevices[index].textContent = supportsTape ? `FD${index} / CMT` : `FD${index}`;
  });
}

modelPicker.addEventListener('change', updateMediaPickers);
updateMediaPickers();

for (const button of form.querySelectorAll('[data-clear]')) {
  button.addEventListener('click', () => { document.getElementById(button.dataset.clear).value = ''; });
}

form.addEventListener('submit', async (event) => {
  event.preventDefault();
  if (start.disabled) return;
  const model = machineModel[modelPicker.value];
  const files = slots.map((slot) => slot.files[0]);
  const first = files.findIndex(Boolean);
  if (first < 0) {
    status.textContent = '起動するメディアを選んでください。';
    return;
  }
  const types = files.map((file) => {
    const extension = file?.name.split('.').at(-1).toLowerCase();
    return Object.hasOwn(mediaType, extension) ? mediaType[extension] : undefined;
  });
  if (files.some((file, index) => file && !types[index])) {
    status.textContent = model === machineModel.x1ck ?
      'D88、2D、TAPのいずれかを選んでください。' : 'D88または2Dを選んでください。';
    return;
  }
  if (model === machineModel.turbo30 && types.includes(mediaType.tap)) {
    status.textContent = 'TAPを使うには機種をX1Ckに切り替えてください。';
    return;
  }
  if (types[0] === mediaType.tap && types[1] === mediaType.tap) {
    status.textContent = 'カセットは1本だけ選んでください。';
    return;
  }
  const device = types[first] === mediaType.tap ? 'CMT' : `FD${first}`;
  start.disabled = true;
  modelPicker.disabled = true;
  status.textContent = `${device}から起動しています…`;
  void player.resumeAudio();
  try {
    const media = await Promise.all(files.map(async (file, index) =>
      file ? { type: types[index], bytes: new Uint8Array(await file.arrayBuffer()) } : null));
    await player.boot(media, device, model);
    clearKeys();
    screen.focus();
  } catch (error) {
    status.textContent = `起動エラー ${error.message}`;
  } finally {
    modelPicker.disabled = false;
    start.disabled = false;
  }
});

function updateKey() {
  const key = Array.from(held.values()).at(-1);
  if (key?.functionNumber) player.functionKey(key.functionNumber);
  else player.key(key?.code ?? 0, key?.keypad ?? false);
}

function clearKeys() {
  held.clear();
  updateKey();
  player.clearJoystick();
}

screen.addEventListener('keydown', (event) => {
  if (event.ctrlKey || event.metaKey || event.altKey || (joystickMode() && joystickKeys.has(event.code))) return;
  const keypad = /^Numpad([0-9])$/.exec(event.code);
  const functionKey = /^F([1-9]|10)$/.exec(event.key);
  const code = special[event.key] ?? (keypad ? keypad[1] : event.key.length === 1 ? event.key.toUpperCase() : '')
    .charCodeAt(0);
  if (!functionKey && !(code > 0 && code < 128)) return;
  event.preventDefault();
  if (event.repeat || held.has(event.code)) return;
  held.set(event.code, { code, keypad: Boolean(keypad), functionNumber: Number(functionKey?.[1]) });
  updateKey();
});
screen.addEventListener('keyup', (event) => {
  if (held.delete(event.code)) updateKey();
});
screen.addEventListener('blur', clearKeys);
window.addEventListener('blur', clearKeys);
document.addEventListener('visibilitychange', clearKeys);
function updateKeyHelp() {
  joystickHelp.hidden = !joystickMode();
  keyboardHelp.hidden = joystickMode();
}

mode.addEventListener('change', () => {
  clearKeys();
  updateKeyHelp();
  screen.focus();
});
updateKeyHelp();
