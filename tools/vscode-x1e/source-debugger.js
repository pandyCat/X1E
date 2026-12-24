const vscode = require("vscode");
const path = require("node:path");
const fs = require("node:fs/promises");
const { samples } = require("./samples");

const threadId = 1;
const frameId = 1;

function hexAddress(address) {
    return address.toString(16).padStart(4, "0");
}

class SourceDebugger {
    constructor(launch, workspacePath) {
        this.launch = launch;
        this.workspacePath = workspacePath;
        this.messages = new vscode.EventEmitter();
        this.onDidSendMessage = this.messages.event;
        this.seq = 1;
        this.queue = Promise.resolve();
        this.breakpoints = new Map();
        this.nextBreakpointId = 1;
        this.installed = new Set();
    }

    enqueue(action) {
        this.queue = this.queue.then(async () => {
            if (!this.disposed) await action();
        }).catch(error => this.event("output", { category: "stderr", output: error.message + "\n" }));
    }

    send(message) {
        if (!this.disposed) this.messages.fire({ seq: this.seq++, ...message });
    }

    event(event, body) {
        this.send({ type: "event", event, body });
    }

    handleMessage(message) {
        if (message.type !== "request") return;
        this.enqueue(async () => {
            const response = { type: "response", command: message.command, request_seq: message.seq };
            let result;
            try {
                result = await this.dispatch(message.command, message.arguments ?? {});
            } catch (error) {
                this.send({ ...response, success: false, message: error.message });
                return;
            }
            this.send({ ...response, success: true, body: result?.body });
            await result?.after?.();
        });
    }

    async dispatch(command, args) {
        switch (command) {
        case "initialize":
            return { body: { supportsConfigurationDoneRequest: true, supportsTerminateRequest: true } };
        case "launch": {
            const format = args.diskFormat ?? "d88";
            const model = args.model ?? "x1ck";
            let program, sample;
            if (args.program !== undefined) {
                if (typeof args.program !== "string" || !args.program.trim()) {
                    throw new Error("program must name a SjASMPlus source file.");
                }
                if (args.sample !== undefined) throw new Error("Choose either program or sample in launch.json.");
                if (args.entryPoint !== undefined && (typeof args.entryPoint !== "string" || !args.entryPoint.trim())) {
                    throw new Error("entryPoint must be a hexadecimal address or a symbol.");
                }
                if (!path.isAbsolute(args.program) && !this.workspacePath) {
                    throw new Error("Use an absolute program path or open a workspace folder.");
                }
                program = path.isAbsolute(args.program) ? path.normalize(args.program)
                    : path.resolve(this.workspacePath, args.program);
                if (!(await fs.stat(program).catch(() => undefined))?.isFile()) {
                    throw new Error(`Cannot find assembly source: ${program}`);
                }
            } else {
                if (args.entryPoint !== undefined) throw new Error("entryPoint requires a custom program.");
                sample = samples.find(candidate => candidate.id === (args.sample ?? "pcg"));
                if (!sample) throw new Error(`sample must be one of: ${samples.map(item => item.id).join(", ")}.`);
            }
            if (!["x1ck", "turbo30"].includes(model)) throw new Error("model must be x1ck or turbo30.");
            if (!["d88", "2d"].includes(format)) throw new Error("diskFormat must be d88 or 2d.");
            this.session = await this.launch({
                format,
                model,
                sample,
                program,
                entryPoint: args.entryPoint,
                onStop: snapshot => this.enqueue(() => this.stopped(snapshot, "breakpoint")),
            });
            if (this.disposed) {
                this.session.close();
                return;
            }
            this.session.done.then(
                () => this.enqueue(() => this.terminate()),
                error => this.enqueue(() => {
                    if (this.terminated) return;
                    this.event("output", { category: "stderr", output: error.message + "\n" });
                    this.terminate();
                }),
            );
            this.snapshot = await this.session.request("status");
            return { after: () => this.event("initialized") };
        }
        case "setBreakpoints":
            return { body: { breakpoints: await this.setBreakpoints(args) } };
        case "setExceptionBreakpoints":
            return { body: { breakpoints: [] } };
        case "configurationDone":
            await this.resume();
            return;
        case "threads":
            return { body: { threads: [{ id: threadId, name: "Z80" }] } };
        case "stackTrace":
            return { body: this.stackTrace() };
        case "scopes":
            return { body: { scopes: [
                { name: "CPU", variablesReference: 1, expensive: false },
                { name: "Alternate registers and interrupts", variablesReference: 2, expensive: false },
            ] } };
        case "variables":
            return { body: { variables: await this.cpuVariables(args.variablesReference) } };
        case "continue":
            await this.resume();
            return {
                body: { allThreadsContinued: true },
                after: () => this.event("continued", { threadId, allThreadsContinued: true }),
            };
        case "pause": {
            const snapshot = await this.session.request("pause");
            return { after: () => this.stopped(snapshot, "pause") };
        }
        case "next": {
            const pc = Number.parseInt(this.snapshot?.pc, 16);
            const returnAddress = this.session.mapping.afterCall.get(pc);
            if (this.snapshot?.state === "paused" && returnAddress !== undefined) {
                if (!this.installed.has(returnAddress) && this.installed.size < 64) {
                    await this.session.request(`add ${hexAddress(returnAddress)}`);
                    this.temporary = returnAddress;
                }
                if (this.temporary === undefined && !this.installed.has(returnAddress)) {
                    throw new Error("Remove a breakpoint to free an address for stepping over this call.");
                }
                try {
                    await this.resume();
                } catch (error) {
                    await this.clearTemporary();
                    throw error;
                }
                return { after: () => this.event("continued", { threadId, allThreadsContinued: true }) };
            }
            return this.step();
        }
        case "stepIn":
            return this.step();
        case "disconnect":
        case "terminate":
            return { after: () => this.terminate() };
        default:
            throw new Error(`Unsupported debug request: ${command}`);
        }
    }

    async cpuVariables(reference) {
        if (this.snapshot?.state !== "paused" || ![1, 2].includes(reference)) return [];
        const variable = (name, value) => ({ name, value, variablesReference: 0 });
        const hex = value => "$" + value.toUpperCase();
        const cpu = [variable("PC", hex(this.snapshot.pc)), variable("Cycles", this.snapshot.cycles)];

        if (!this.registers) {
            try {
                this.registers = await this.session.request("registers");
            } catch (error) {
                if (error.message !== "Unknown debug command") throw error;
                const unavailable = variable("Registers", "Use the updated Windows X1E executable.");
                return reference === 1 ? [...cpu, unavailable] : [unavailable];
            }
        }
        const registers = this.registers;
        const values = names => names.map(name => variable(name, hex(registers[name])));
        if (reference === 2) return [
            ...values(["AF'", "BC'", "DE'", "HL'", "I", "R"]),
            ...["IM", "IFF1", "IFF2"].map(name => variable(name, registers[name])),
        ];

        const halves = ["AF", "BC", "DE", "HL"].flatMap(pair => [
            variable(pair[0], hex(registers[pair].slice(0, 2))),
            variable(pair[1], hex(registers[pair].slice(2))),
        ]);
        return [...cpu, ...values(["SP", "AF", "BC", "DE", "HL", "IX", "IY"]), ...halves];
    }

    async step() {
        const snapshot = await this.session.request("step");
        return { after: () => this.stopped(snapshot, "step") };
    }

    async resume() {
        this.snapshot = await this.session.request("resume");
    }

    async clearTemporary() {
        const address = this.temporary;
        if (address === undefined) return;
        if (!this.installed.has(address)) await this.session.request(`remove ${hexAddress(address)}`);
        this.temporary = undefined;
    }

    async stopped(snapshot, reason) {
        if (this.terminated) return;
        const old = this.snapshot;
        if (reason === "breakpoint" && old?.state === "paused" && old.pc === snapshot.pc && old.cycles === snapshot.cycles) return;
        this.snapshot = snapshot;
        this.registers = undefined;
        const pc = Number.parseInt(snapshot.pc, 16);
        const ids = [...this.breakpoints.values()].flat().filter(bp => bp.addresses.includes(pc)).map(bp => bp.id);
        if (reason === "breakpoint" && pc === this.temporary && !ids.length) reason = "step";
        const body = { reason, threadId, allThreadsStopped: true };
        if (reason === "breakpoint" && ids.length) body.hitBreakpointIds = ids;
        try {
            await this.clearTemporary();
        } finally {
            this.event("stopped", body);
        }
    }

    stackTrace() {
        if (this.snapshot?.state !== "paused") return { stackFrames: [], totalFrames: 0 };
        const { byAddress } = this.session.mapping;
        const pc = this.snapshot.pc;
        const location = byAddress.get(Number.parseInt(pc, 16));
        return { stackFrames: [{
            id: frameId,
            name: `Z80 $${pc.toUpperCase()}`,
            instructionPointerReference: "0x" + pc,
            source: location?.source,
            line: location?.line ?? 0,
            column: location ? 1 : 0,
        }], totalFrames: 1 };
    }

    async setBreakpoints(args) {
        const file = args.source?.path && this.session.mapping.findFile(args.source.path);
        if (!file) {
            return (args.breakpoints ?? []).map(bp => ({
                line: bp.line, verified: false, message: "Source is outside the assembled program.",
            }));
        }
        const { source, byLine } = file;
        const otherBreakpoints = [...this.breakpoints].filter(([key]) => key !== file).flatMap(([, list]) => list);
        const desired = new Set(otherBreakpoints.flatMap(bp => bp.addresses));
        const previous = this.breakpoints.get(file) ?? [];
        const replacements = [];
        const replies = (args.breakpoints ?? []).map(bp => {
            const addresses = byLine.get(bp.line);
            const unverified = message => ({ line: bp.line, verified: false, message, source });
            if (bp.condition || bp.hitCondition || bp.logMessage) {
                return unverified("Only unconditional source breakpoints are supported.");
            }
            if (!addresses) return unverified("No Z80 instruction on this line.");
            const requested = new Set([...desired, ...addresses]);
            if (this.temporary !== undefined) requested.add(this.temporary);
            if (requested.size > 64) {
                return unverified("X1E supports up to 64 breakpoint addresses.");
            }
            for (const address of addresses) desired.add(address);
            const id = previous.find(item => item.line === bp.line)?.id ?? this.nextBreakpointId++;
            replacements.push({ id, line: bp.line, addresses });
            return { id, line: bp.line, verified: true, source };
        });
        for (const address of this.installed) {
            if (desired.has(address)) continue;
            if (this.temporary !== address) await this.session.request(`remove ${hexAddress(address)}`);
            this.installed.delete(address);
        }
        for (const address of desired) {
            if (this.installed.has(address)) continue;
            if (address !== this.temporary) await this.session.request(`add ${hexAddress(address)}`);
            this.installed.add(address);
        }
        this.breakpoints.set(file, replacements);
        return replies;
    }

    terminate() {
        if (this.terminated) return;
        this.terminated = true;
        this.session?.close();
        this.event("terminated");
    }

    dispose() {
        this.disposed = true;
        this.session?.close();
        this.messages.dispose();
    }
}

function registerSourceDebugger(context, launch) {
    context.subscriptions.push(vscode.debug.registerDebugAdapterDescriptorFactory("x1e", {
        createDebugAdapterDescriptor(session) {
            return new vscode.DebugAdapterInlineImplementation(new SourceDebugger(launch, session.workspaceFolder?.uri.fsPath));
        },
    }));
}

module.exports = { registerSourceDebugger };
