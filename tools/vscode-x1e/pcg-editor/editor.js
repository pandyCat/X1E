const vscode = acquireVsCodeApi();
const editor = document.getElementById("editor");
const bank = document.getElementById("bank");
const selected = document.getElementById("selected-code");
const palette = document.getElementById("palette");
const pixels = document.getElementById("pixels");
const status = document.getElementById("status");
document.getElementById("export-binary").addEventListener("click", () => vscode.postMessage({ type: "export" }));
const japanese = document.documentElement.lang === "ja";
const names = japanese
    ? ["?", "?", "?", "????", "?", "???", "?", "?"]
    : ["Black", "Blue", "Red", "Magenta", "Green", "Cyan", "Yellow", "White"];
let colorIndex = 7;
let code = vscode.getState()?.code;
let glyphs, colors;

function codeLabel(value) {
    return value.toString(16).padStart(2, "0").toUpperCase();
}

function button(parent, label, action) {
    const element = document.createElement("button");
    element.type = "button";
    element.setAttribute("aria-label", label);
    element.title = label;
    element.addEventListener("click", action);
    parent.append(element);
    return element;
}

const tiles = Array.from({ length: 256 }, (_, value) => {
    const label = codeLabel(value);
    const tile = button(bank, `$${label}`, () => selectCode(value));
    tile.tabIndex = -1;
    const preview = document.createElement("canvas");
    preview.width = preview.height = 8;
    preview.setAttribute("aria-hidden", "true");
    const text = document.createElement("span");
    text.textContent = label;
    tile.append(preview, text);
    return { tile, preview };
});

bank.addEventListener("keydown", event => {
    const offsets = { ArrowLeft: -1, ArrowRight: 1, ArrowUp: -16, ArrowDown: 16 };
    const offset = offsets[event.key];
    if (offset === undefined || code === undefined) return;
    event.preventDefault();
    const next = Math.max(0, Math.min(255, code + offset));
    selectCode(next);
    tiles[next].tile.focus();
});

const swatches = names.map((name, index) => button(palette, name, () => {
    colorIndex = index;
    updatePalette();
}));

function updatePalette() {
    swatches.forEach((swatch, index) => swatch.setAttribute("aria-pressed", index === colorIndex));
}
updatePalette();

const dots = Array.from({ length: 64 }, (_, index) => button(pixels, "", () => {
    if (glyphs) vscode.postMessage({ type: "paint", code, index, color: colorIndex });
}));

function selectCode(value) {
    if (!glyphs) return;
    code = value;
    vscode.setState({ code });
    tiles.forEach(({ tile }, index) => {
        tile.tabIndex = index === code ? 0 : -1;
        tile.setAttribute("aria-pressed", index === code);
    });
    selected.textContent = `${japanese ? "?????" : "Character code"} $${codeLabel(code)}`;
    [...glyphs[code].join("")].forEach((color, index) => {
        const column = index % 8 + 1;
        const row = Math.floor(index / 8) + 1;
        const label = japanese ? `${row}? ${column}? ${names[color]}` : `Column ${column}, row ${row}: ${names[color]}`;
        dots[index].style.backgroundColor = colors[color];
        dots[index].setAttribute("aria-label", label);
        dots[index].title = label;
    });
}

window.addEventListener("message", ({ data }) => {
    status.textContent = data.error ?? "";
    editor.hidden = Boolean(data.error);
    if (data.error) return;
    const previous = glyphs;
    glyphs = data.glyphs;
    colors = data.colors;
    swatches.forEach((swatch, index) => { swatch.style.backgroundColor = colors[index]; });
    for (const [index, { preview }] of tiles.entries()) {
        const rows = glyphs[index];
        if (previous?.[index].join("") === rows.join("")) continue;
        const ctx = preview.getContext("2d");
        rows.forEach((row, y) => {
            [...row].forEach((color, x) => {
                ctx.fillStyle = colors[color];
                ctx.fillRect(x, y, 1, 1);
            });
        });
    }
    const firstDefined = glyphs.findIndex(rows => rows.some(row => row !== "00000000"));
    selectCode(Number.isInteger(code) && code >= 0 && code < 256 ? code : Math.max(0, firstDefined));
});
vscode.postMessage({ type: "ready" });
