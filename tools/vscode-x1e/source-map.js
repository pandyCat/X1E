const path = require("node:path");

// The SjASMPlus listing records the original
// source line even when DUP emits that instruction at several addresses.
const instruction = /^(?:adc|add|and|bit|call|ccf|cp|cpd|cpdr|cpi|cpir|cpl|daa|dec|di|djnz|ei|ex|exx|halt|im|in|inc|ind|indr|ini|inir|jp|jr|ld|ldd|lddr|ldi|ldir|neg|nop|or|otdr|otir|out|outd|outi|pop|push|res|ret|reti|retn|rl|rla|rlc|rlca|rld|rr|rra|rrc|rrca|rrd|rst|sbc|scf|set|sla|sll|sra|srl|sub|xor)\b/i;

function sourceMap(listing, sourcePath) {
    const byAddress = new Map();
    const byFile = new Map();
    const afterCall = new Map();
    const files = [];
    const fileKey = candidate => path.resolve(candidate).toLowerCase();
    for (const line of listing.split(/\r?\n/)) {
        if (line.startsWith("# file opened: ")) {
            const base = files.length ? path.dirname(files.at(-1)) : path.dirname(sourcePath);
            files.push(path.resolve(base, line.slice("# file opened: ".length)));
            continue;
        }
        if (line.startsWith("# file closed: ")) {
            files.pop();
            continue;
        }
        if (!files.length) continue;
        const row = /^\s*(\d+)\+*\s+([0-9a-f]{4}) ((?:[0-9a-f]{2} )*[0-9a-f]{2})\s{2,}>?\s*(.*)$/i.exec(line);
        if (!row) continue;
        const [, number, hex, bytes, sourceText] = row;
        const code = sourceText.replace(/^\S+:\s*/, "");
        if (!instruction.test(code)) continue;
        const address = Number.parseInt(hex, 16);
        const lineNumber = Number(number);
        const file = files.at(-1);
        const key = fileKey(file);
        if (!byFile.has(key)) {
            byFile.set(key, { source: { name: path.basename(file), path: file }, byLine: new Map() });
        }
        const { source, byLine } = byFile.get(key);
        byAddress.set(address, { source, line: lineNumber });
        if (/^(?:call|rst)\b/i.test(code)) afterCall.set(address, (address + bytes.split(" ").length) & 0xffff);
        const addresses = byLine.get(lineNumber) ?? [];
        addresses.push(address);
        byLine.set(lineNumber, addresses);
    }
    if (!byAddress.size) throw new Error("SjASMPlus listing has no executable source lines.");
    return { byAddress, afterCall, findFile: file => byFile.get(fileKey(file)) };
}

module.exports = { sourceMap };
