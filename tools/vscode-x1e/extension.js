const vscode = require("vscode");
const fs = require("node:fs/promises");
const path = require("node:path");
const { spawn } = require("node:child_process");
const { makeDisks } = require("./disk");
const { readAssemblerHex } = require("./assembler-hex");
const { samples } = require("./samples");
const { parsePcg, encodePcg } = require("./pcg");
const { registerPcgEditor } = require("./pcg-editor");

const { debugConnection, parseSymbols, resolveAddress } = require("./debug");
const { registerMemoryViewer } = require("./memory-viewer");
const { sourceMap } = require("./source-map");
const { registerSourceDebugger } = require("./source-debugger");

function activate(context) {
    registerPcgEditor(context);
    const output = vscode.window.createOutputChannel("X1E");
    let building = false;
    let emulator;
    let debugSession;
    const notifyStopped = registerMemoryViewer(context, () => debugSession);

    function run(executable, args, cwd, onExit) {
        output.appendLine([executable, ...args].map(arg => JSON.stringify(arg)).join(" "));
        const child = spawn(executable, args, { cwd, windowsHide: true });
        child.stdout.on("data", data => output.append(data.toString()));
        child.stderr.on("data", data => output.append(data.toString()));
        const done = new Promise((resolve, reject) => {
            child.once("error", reject);
            child.once("close", (code, signal) => {
                if (code === 0) resolve();
                else reject(new Error(`${path.basename(executable)} exited with ${signal || code}.`));
            });
        });
        done.finally(() => onExit?.()).catch(() => {});
        return { child, done };
    }

    function selectSample() {
        return vscode.window.showQuickPick(samples, { placeHolder: "Select an X1E sample" });
    }

    async function selectModel() {
        const target = await vscode.window.showQuickPick([
            { label: "X1Ck", model: "x1ck" },
            { label: "X1 turbo model 30", model: "turbo30" },
        ], { placeHolder: "Select the X1E target" });
        return target?.model;
    }

    function selectDiskFormat() {
        return vscode.window.showQuickPick(["d88", "2d"], { placeHolder: "Select the disk format to boot in X1E" });
    }

    function sampleSource(sample) {
        return vscode.Uri.joinPath(context.extensionUri, "sample", sample.file);
    }

    async function openSampleSource(sample) {
        return vscode.window.showTextDocument(sampleSource(sample));
    }

    async function debugSampleSource() {
        const activePath = vscode.window.activeTextEditor?.document.uri.fsPath.toLowerCase();
        const sample = samples.find(item => sampleSource(item).fsPath.toLowerCase() === activePath) ?? await selectSample();
        if (!sample) return;
        const model = await selectModel();
        if (!model) return;
        const diskFormat = await selectDiskFormat();
        if (!diskFormat) return;
        await openSampleSource(sample);
        await vscode.debug.startDebugging(undefined, {
            type: "x1e", request: "launch", name: `X1E: ${sample.label}`, sample: sample.id, model, diskFormat,
        });
    }

    async function build(launch, startPaused = false, adapter) {
        if (building || (launch && emulator)) {
            const message = "Finish the active build or close the X1E window before running again.";
            if (adapter) throw new Error(message);
            vscode.window.showWarningMessage(message);
            return;
        }
        building = true;
        try {
            const input = vscode.window.tabGroups.activeTabGroup.activeTab?.input;
            const pcgUri = input instanceof vscode.TabInputCustom && input.viewType === "x1e.pcg"
                ? input.uri : vscode.Uri.joinPath(context.extensionUri, "sample", "sample.x1pcg");
            const program = adapter?.program;
            const targetSample = program ? undefined : adapter?.sample ?? await selectSample();
            if (!program && !targetSample) return;
            const config = vscode.workspace.getConfiguration("x1e");
            const model = adapter?.model ?? (launch ? await selectModel() : undefined);
            if (launch && !model) return;
            const format = adapter?.format ?? (launch ? await selectDiskFormat() : undefined);
            if (launch && !format) return;
            let executable, iplRom, fontRom, font16Rom;
            if (launch) {
                const prefix = model === "turbo30" ? "turbo30." : "";
                const requiredPath = key => {
                    const value = config.get(key);
                    if (typeof value !== "string" || !path.isAbsolute(value)) {
                        throw new Error(`Set an absolute path for x1e.${key}.`);
                    }
                    return value;
                };
                executable = requiredPath("executable");
                iplRom = requiredPath(`${prefix}iplRom`);
                fontRom = requiredPath(`${prefix}fontRom`);
                if (model === "turbo30" && config.get("turbo30.font16Rom")) {
                    font16Rom = requiredPath("turbo30.font16Rom");
                }
            }

            const sourcePath = program ?? sampleSource(targetSample).fsPath;
            const sourceDirectory = path.dirname(sourcePath);
            const disk = program ? path.basename(program, path.extname(program)) : targetSample.disk;
            const directory = program ? path.join(sourceDirectory, "build", "x1e") : context.globalStorageUri.fsPath;
            await fs.mkdir(directory, { recursive: true });
            const staging = await fs.mkdtemp(path.join(directory, ".assemble-"));
            let symbols, mapping;
            try {
                const binary = path.join(staging, "program.bin");
                if (targetSample?.pcgBinary) {
                    const document = await vscode.workspace.openTextDocument(pcgUri);
                    await fs.writeFile(path.join(staging, targetSample.pcgBinary), encodePcg(parsePcg(document.getText())));
                    output.appendLine(`PCG: ${pcgUri.fsPath}`);
                }
                const symbolFile = path.join(staging, "program.sym");
                const listing = path.join(staging, "program.lst");
                const hexFile = path.join(staging, "program.hex");
                const options = [`--sym=${symbolFile}`, `--inc=${staging}`];
                options.push(program ? `--hex=${hexFile}` : `--raw=${binary}`);
                if (adapter) options.push("--fullpath=on", `--lst=${listing}`);
                if (program) output.appendLine(`Source: ${sourcePath}`);
                await run(config.get("assembler"), [...options, sourcePath], sourceDirectory).done;
                if (adapter) mapping = sourceMap(await fs.readFile(listing, "utf8"), sourcePath);
                symbols = parseSymbols(await fs.readFile(symbolFile, "utf8"));
                let images;
                if (program) {
                    const { program: code, loadAddress } = readAssemblerHex(await fs.readFile(hexFile, "utf8"));
                    const entryPoint = adapter.entryPoint === undefined ? loadAddress
                        : resolveAddress(adapter.entryPoint, symbols);
                    images = makeDisks(code, { loadAddress, entryPoint, name: disk });
                } else {
                    images = makeDisks(await fs.readFile(binary));
                }
                await fs.writeFile(path.join(staging, "program.d88"), images.d88);
                await fs.writeFile(path.join(staging, "program.2d"), images.raw);
                await fs.rename(path.join(staging, "program.d88"), path.join(directory, `${disk}.d88`));
                await fs.rename(path.join(staging, "program.2d"), path.join(directory, `${disk}.2d`));
            } finally {
                await fs.rm(staging, { recursive: true, force: true });
            }
            output.appendLine(`Built ${disk}.d88 and ${disk}.2d in ${directory}`);
            output.show(true);
            if (launch) {
                const args = ["--model", model, "--ipl", iplRom, "--font", fontRom,
                    "--disk", path.join(directory, `${disk}.${format}`), "--real-time-disk", "--debug-stdio"];
                if (font16Rom) args.push("--font16", font16Rom);
                if (startPaused) args.push("--debug-paused");
                const process = run(executable, args, directory, () => {
                    emulator = undefined;
                    debugSession = undefined;
                });
                emulator = process.child;
                const connection = debugConnection(emulator, adapter?.onStop ?? notifyStopped);
                if (adapter) {
                    return { request: connection, mapping, done: process.done, close: () => process.child.kill() };
                }
                debugSession = { request: connection, symbols };
                if (startPaused) await vscode.commands.executeCommand("x1e.memoryViewer");
                process.done.catch(reportError);
            }
            return directory;
        } catch (error) {
            if (adapter) throw error;
            reportError(error);
        } finally {
            building = false;
        }
    }

    function reportError(error) {
        output.appendLine(error.message);
        output.show(true);
        vscode.window.showErrorMessage(`X1E: ${error.message}`);
    }

    registerSourceDebugger(context, adapter => build(true, true, adapter));
    context.subscriptions.push(
        output,
        { dispose: () => emulator?.kill() },
        vscode.commands.registerCommand("x1e.openSampleSource", async () => {
            const sample = await selectSample();
            if (sample) await openSampleSource(sample);
        }),
        vscode.commands.registerCommand("x1e.debugSampleSource", debugSampleSource),
        vscode.commands.registerCommand("x1e.buildSample", () => build(false)),
        vscode.commands.registerCommand("x1e.runSample", () => build(true)),
        vscode.commands.registerCommand("x1e.debugSample", () => build(true, true)),
    );
}

module.exports = { activate };
