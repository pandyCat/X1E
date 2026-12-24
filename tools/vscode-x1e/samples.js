const samples = [
    { id: "pcg", label: "PCG and PSG", file: "boot.asm", disk: "sample", pcgBinary: "sample.pcg.bin" },
    { id: "pcg-incbin", label: "Multiple PCG Characters (INCBIN)", file: "pcg-multiple.asm", disk: "pcg-multiple",
        pcgBinary: "glyphs.pcg.bin" },
    { id: "text", label: "Text VRAM and attributes", file: "text.asm", disk: "text" },
    { id: "graphics", label: "Graphics VRAM and color planes", file: "graphics.asm", disk: "graphics" },
    { id: "joystick", label: "Joystick input", file: "joystick.asm", disk: "joystick" },
];

module.exports = { samples };
