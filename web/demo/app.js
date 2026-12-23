import { createPlayer, bindJoystick, mediaType } from './player.js';

const status = document.querySelector('#status');
const canvas = document.querySelector('#screen');
const player = createPlayer(canvas, (message) => { status.textContent = message; });
bindJoystick(player, document.querySelector('.pad'), document);

try {
  const response = await fetch('./Isana-X1.d88');
  if (!response.ok) throw new Error(`Isana-X1.d88 を読み込めませんでした（HTTP ${response.status}）。`);
  await player.boot([{ type: mediaType.d88, bytes: new Uint8Array(await response.arrayBuffer()) }]);
} catch (error) {
  status.textContent = `起動エラー ${error.message}`;
}
