const readline = require("node:readline");

function debugConnection(child, onStop) {
    const lines = readline.createInterface({ input: child.stdout });
    let pending;
    let closed = false;

    function disconnect(error) {
        closed = true;
        lines.close();
        pending?.(error);
    }

    child.once("error", disconnect);
    child.stdin.on("error", disconnect);
    child.once("close", () => disconnect(new Error("X1E has closed.")));
    lines.on("line", line => {
        if (!line.startsWith("X1DBG ")) return;
        if (line.startsWith("X1DBG registers ")) {
            const entries = line.slice("X1DBG registers ".length).split(" ");
            if (entries.length !== 16 || entries.some(entry => !/^[A-Z][A-Z0-9']*=[0-9a-f]{1,4}$/.test(entry))) {
                pending?.(new Error("Invalid X1E register reply."));
                return;
            }
            pending?.(null, Object.fromEntries(entries.map(entry => entry.split("="))));
            return;
        }
        const match = /^X1DBG (ok|stop) (paused|running) ([0-9a-f]{4}) (\d+) (normal|breakpoint) (-|(?:[0-9a-f]{4})+)(?: ([0-9a-f]+))?$/.exec(line);
        if (!match) {
            pending?.(new Error(line.replace(/^X1DBG (?:error )?/, "")));
            return;
        }
        const [, kind, state, pc, cycles, reason, addresses, data] = match;
        const snapshot = { state, pc, cycles, reason, breakpoints: addresses.match(/.{4}/g) ?? [], data };
        if (kind === "stop") onStop?.(snapshot);
        else pending?.(null, snapshot);
    });

    return function request(command) {
        if (closed) return Promise.reject(new Error("Restart X1E to reconnect the memory viewer."));
        if (pending) return Promise.reject(new Error("A memory viewer request is already in progress."));
        return new Promise((resolve, reject) => {
            const timeout = setTimeout(() => disconnect(new Error(
                "X1E did not reply. Check that x1e.executable points to the Windows build from this branch."
            )), 3000);
            pending = (error, result) => {
                clearTimeout(timeout);
                pending = undefined;
                if (error) reject(error);
                else resolve(result);
            };
            child.stdin.write(command + "\n", error => {
                if (error) disconnect(error);
            });
        });
    };
}

function parseSymbols(text) {
    const symbols = new Map();
    for (const match of text.matchAll(/^([^\s:]+):\s+EQU\s+0x([0-9a-f]+)\s*$/gim)) {
        const address = Number.parseInt(match[2], 16);
        if (address <= 0xffff) symbols.set(match[1], address);
    }
    return symbols;
}

function resolveAddress(text, symbols) {
    const name = text.trim();
    if (symbols.has(name)) return symbols.get(name);
    const hex = /^(?:\$|0x)?([0-9a-f]{1,4})$/i.exec(name);
    if (hex) return Number.parseInt(hex[1], 16);
    throw new Error("Enter a hexadecimal address (0000-FFFF) or a symbol from the running build.");
}

function memoryRows(address, data) {
    const bytes = Buffer.from(data, "hex");
    const rows = [];
    for (let offset = 0; offset < bytes.length; offset += 16) {
        const row = bytes.subarray(offset, offset + 16);
        const hex = [...row].map(byte => byte.toString(16).padStart(2, "0")).join(" ").toUpperCase();
        const ascii = [...row].map(byte => byte >= 32 && byte <= 126 ? String.fromCharCode(byte) : ".").join("");
        rows.push(`${(address + offset).toString(16).padStart(4, "0").toUpperCase()}  ${hex.padEnd(47)}  ${ascii}`);
    }
    return rows.join("\n");
}

module.exports = { debugConnection, parseSymbols, resolveAddress, memoryRows };
