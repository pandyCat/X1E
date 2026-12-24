const cylinders = 40;
const sides = 2;
const sectors = 16;
const bytesPerSector = 256;
const tracks = cylinders * sides;
const bootSector = 32;
function makeDisks(program, { loadAddress = 0x2000, entryPoint = loadAddress, name = "X1E SAMPLE" } = {}) {
    if (!Number.isInteger(loadAddress) || loadAddress < 0x2000
        || program.length === 0 || loadAddress + program.length > 0xe000) {
        throw new Error("IPL program must fit in RAM from $2000 through $DFFF.");
    }

    if (!Number.isInteger(entryPoint) || entryPoint < loadAddress || entryPoint >= loadAddress + program.length) {
        throw new Error("IPL entry point must be inside the loaded program.");
    }

    const title = name.toUpperCase().replace(/[^ -~]/g, "_").slice(0, 13);
    const raw = Buffer.alloc(tracks * sectors * bytesPerSector);
    raw[0] = 1;
    raw.write(`${title.padEnd(13)}Sys `, 1, "ascii");
    raw.writeUInt16LE(program.length, 0x12);
    raw.writeUInt16LE(loadAddress, 0x14);
    raw.writeUInt16LE(entryPoint, 0x16);
    raw.writeUInt16LE(bootSector, 0x1e);
    program.copy(raw, bootSector * bytesPerSector);

    const headerSize = 0x2b0;
    const recordSize = 16 + bytesPerSector;
    const d88 = Buffer.alloc(headerSize + tracks * sectors * recordSize);
    d88.write(title, "ascii");
    d88[0x1a] = 0x10;
    d88.writeUInt32LE(d88.length, 0x1c);
    for (let track = 0; track < tracks; track++) {
        const trackOffset = headerSize + track * sectors * recordSize;
        d88.writeUInt32LE(trackOffset, 0x20 + track * 4);
        for (let sector = 0; sector < sectors; sector++) {
            const offset = trackOffset + sector * recordSize;
            d88[offset] = Math.floor(track / sides);
            d88[offset + 1] = track % sides;
            d88[offset + 2] = sector + 1;
            d88[offset + 3] = 1;
            d88.writeUInt16LE(sectors, offset + 4);
            d88.writeUInt16LE(bytesPerSector, offset + 14);
            const start = (track * sectors + sector) * bytesPerSector;
            raw.copy(d88, offset + 16, start, start + bytesPerSector);
        }
    }
    return { d88, raw };
}

module.exports = { makeDisks };
