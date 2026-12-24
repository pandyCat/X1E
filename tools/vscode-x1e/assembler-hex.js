function readAssemblerHex(text) {
    const memory = Buffer.alloc(0x10000);
    const written = new Uint8Array(memory.length);
    let first = memory.length;
    let end = 0;
    let eof = false;

    for (const [index, line] of text.trim().split(/\r?\n/).entries()) {
        if (eof || !/^:(?:[0-9a-f]{2}){5,}$/i.test(line)) {
            throw new Error(`Invalid SjASMPlus HEX record at line ${index + 1}.`);
        }
        const record = Buffer.from(line.slice(1), "hex");
        const size = record[0];
        const address = record.readUInt16BE(1);
        const type = record[3];
        if (record.length !== size + 5 || (record.reduce((sum, byte) => sum + byte, 0) & 0xff) !== 0) {
            throw new Error(`Invalid SjASMPlus HEX size or checksum at line ${index + 1}.`);
        }
        if (type === 1 && size === 0 && address === 0) {
            eof = true;
            continue;
        }
        if (type !== 0 || address + size > memory.length) {
            throw new Error("Expected SjASMPlus HEX data in a single Z80 address space.");
        }
        if (!size) continue;
        const last = address + size;
        if (written.subarray(address, last).includes(1)) {
            throw new Error(`Overlapping output at HEX line ${index + 1}.`);
        }
        written.fill(1, address, last);
        record.copy(memory, address, 4, 4 + size);
        first = Math.min(first, address);
        end = Math.max(end, last);
    }
    if (!eof || first >= end) throw new Error("SjASMPlus HEX output contains no complete program.");
    return { program: memory.subarray(first, end), loadAddress: first };
}

module.exports = { readAssemblerHex };
