const vscode = require("vscode");
const { randomUUID } = require("node:crypto");
const { resolveAddress, memoryRows } = require("./debug");

function registerMemoryViewer(context, getSession) {
    let panel;
    context.subscriptions.push({ dispose: () => panel?.dispose() });
    context.subscriptions.push(vscode.commands.registerCommand("x1e.memoryViewer", () => {
        if (panel) {
            panel.reveal(vscode.ViewColumn.Beside);
            void panel.webview.postMessage({ refresh: true });
            return;
        }
        const view = vscode.window.createWebviewPanel("x1e.memoryViewer", "X1E Memory",
            vscode.ViewColumn.Beside, { enableScripts: true, localResourceRoots: [] });
        panel = view;
        const nonce = randomUUID();
        const messages = view.webview.onDidReceiveMessage(async message => {
            const { command } = message;
            if (!["status", "pause", "resume", "step", "read", "add", "remove"].includes(command)) return;
            try {
                const session = getSession();
                if (!session) throw new Error("Start X1E with Build and Run Sample.");
                let address;
                let request = command;
                if (command === "read" || command === "add" || command === "remove") {
                    if (typeof message.target !== "string") throw new Error("Enter an address or symbol.");
                    address = resolveAddress(message.target, session.symbols);
                    const hex = address.toString(16);
                    if (command === "read") {
                        if (!["ram", "cpu"].includes(message.space)) throw new Error("Invalid address space.");
                        const length = Math.min(128, 0x10000 - address);
                        request = `read ${message.space} ${hex} ${length.toString(16)}`;
                    } else {
                        request = `${command} ${hex}`;
                    }
                }
                const snapshot = await session.request(request);
                if (getSession() !== session) throw new Error("X1E has closed.");
                const memory = snapshot.data === undefined ? undefined : memoryRows(address, snapshot.data);
                void view.webview.postMessage({ ...snapshot, data: undefined, memory });
            } catch (error) {
                void view.webview.postMessage({ error: error.message });
            }
        });
        view.onDidDispose(() => {
            messages.dispose();
            panel = undefined;
        });
        view.webview.html = `<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; script-src 'nonce-${nonce}'; style-src 'nonce-${nonce}'">
<title>X1E Memory</title>
<style nonce="${nonce}">
body { padding: 1rem; }
form { display: flex; align-items: center; flex-wrap: wrap; gap: .5rem; margin: .75rem 0; }
input, select { color: var(--vscode-input-foreground); background: var(--vscode-input-background); }
button { padding: .25rem .65rem; color: var(--vscode-button-foreground); background: var(--vscode-button-background); border: 1px solid var(--vscode-contrastBorder, transparent); }
pre { overflow: auto; font-family: var(--vscode-editor-font-family), monospace; }
</style></head><body>
<button id="pause" type="button">Pause</button>
<button id="resume" type="button">Resume</button>
<button id="step" type="button" disabled>Step instruction</button>
<form id="memory">
<label for="target">Address or symbol</label>
<input id="target" value="$2000" required maxlength="128" spellcheck="false">
<select id="space" aria-label="Address space"><option value="ram">RAM</option><option value="cpu">CPU map</option></select>
<button type="submit">Read</button>
</form>
<form id="breakpoint">
<label for="breakpoint-target">Breakpoint address or symbol</label>
<input id="breakpoint-target" value="sample_start" required maxlength="128" spellcheck="false">
<button type="submit">Add breakpoint</button>
<button id="remove" type="button">Remove breakpoint</button>
</form>
<p id="breakpoints"></p>
<p id="status" role="status"></p>
<pre id="dump" aria-label="Memory snapshot"></pre>
<script nonce="${nonce}">
const vscode = acquireVsCodeApi();
const controls = document.querySelectorAll("button");
const status = document.getElementById("status");
const dump = document.getElementById("dump");
const step = document.getElementById("step");
const breakpoints = document.getElementById("breakpoints");
const breakpointTarget = document.getElementById("breakpoint-target");
let busy = false;
let paused = false;
function send(command, target = document.getElementById("target").value) {
    if (busy) return;
    busy = true;
    controls.forEach(button => { button.disabled = true; });
    vscode.postMessage({ command, target, space: document.getElementById("space").value });
}
document.getElementById("pause").onclick = () => send("pause");
document.getElementById("resume").onclick = () => send("resume");
document.getElementById("memory").onsubmit = event => { event.preventDefault(); send("read"); };
step.onclick = () => send("step");
document.getElementById("breakpoint").onsubmit = event => {
    event.preventDefault();
    send("add", breakpointTarget.value);
};
document.getElementById("remove").onclick = () => send("remove", breakpointTarget.value);
window.addEventListener("message", ({ data }) => {
    if (data.refresh) { send("status"); return; }
    if (!data.event) busy = false;
    if (!data.error) {
        paused = data.state === "paused";
        breakpoints.textContent = "Breakpoints: " +
            (data.breakpoints.map(address => "$" + address.toUpperCase()).join(", ") || "none");
    }
    controls.forEach(button => { button.disabled = busy; });
    step.disabled = busy || !paused;
    const state = data.reason === "breakpoint" ? "breakpoint hit" : data.state;
    status.textContent = data.error || state + " | PC $" + data.pc.toUpperCase() + " | cycles " + data.cycles;
    dump.textContent = data.memory ?? "";
});
send("status");
</script></body></html>`;
    }));
    return snapshot => {
        void panel?.webview.postMessage({ ...snapshot, event: true });
    };
}

module.exports = { registerMemoryViewer };
