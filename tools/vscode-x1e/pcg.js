const colors = ["#000000", "#0000ff", "#ff0000", "#ff00ff", "#00ff00", "#00ffff", "#ffff00", "#ffffff"];
const emptyRow = "00000000";

function validateGlyph(rows) {
    if (!Array.isArray(rows) || rows.length !== 8 || rows.some(row => typeof row !== "string" || !/^[0-7]{8}$/.test(row))) {
        throw new Error("Each PCG character requires eight rows of eight color indices (0-7).");
    }
    return rows;
}

function parsePcg(text) {
    const { rows, glyphs } = JSON.parse(text);
    const bank = Array.from({ length: 256 }, () => Array(8).fill(emptyRow));
    if (rows !== undefined && glyphs === undefined) {
        bank[0x80] = validateGlyph(rows);
        return bank;
    }
    if (rows !== undefined || !glyphs || typeof glyphs !== "object" || Array.isArray(glyphs)) {
        throw new Error("PCG requires a glyphs object keyed by two-digit hexadecimal character codes.");
    }
    const seen = new Set();
    for (const [key, glyph] of Object.entries(glyphs)) {
        if (!/^[0-9a-f]{2}$/i.test(key)) throw new Error(`Invalid PCG character code: ${key}.`);
        const code = Number.parseInt(key, 16);
        if (seen.has(code)) throw new Error(`Duplicate PCG character code: ${key}.`);
        seen.add(code);
        bank[code] = validateGlyph(glyph);
    }
    return bank;
}

function serializePcg(bank) {
    const glyphs = {};
    bank.forEach((rows, code) => {
        if (rows.some(row => row !== emptyRow)) glyphs[code.toString(16).padStart(2, "0").toUpperCase()] = rows;
    });
    return JSON.stringify({ glyphs }, null, 2) + "\n";
}

function encodePcg(bank) {
    // Character code, then scanline, then blue, red and green plane bytes.
    return Buffer.from(bank.flatMap(rows => rows.flatMap(row => [1, 2, 4].map(plane =>
        [...row].reduce((byte, color) => (byte << 1) | Number((Number(color) & plane) !== 0), 0)))));
}

module.exports = { colors, parsePcg, serializePcg, encodePcg };
