const vscode = require("vscode");
const { randomUUID } = require("node:crypto");
const { colors, parsePcg, serializePcg, encodePcg } = require("./pcg");

function registerPcgEditor(context) {
    const pendingEdits = new WeakMap();
    const japanese = vscode.env.language.toLowerCase().startsWith("ja");

    async function exportBinary(document) {
        try {
            await pendingEdits.get(document);
            const binary = encodePcg(parsePcg(document.getText()));
            const target = await vscode.window.showSaveDialog({
                defaultUri: document.uri.with({ path: document.uri.path.replace(/\.x1pcg$/i, ".pcg.bin") }),
                filters: { "PCG binary": ["bin"] },
                title: japanese ? "PCG バイナリを書き出す" : "Export PCG Binary",
            });
            if (!target) return;
            if (!/\.bin$/i.test(target.path)) throw new Error("Use a .bin file for PCG export.");
            await vscode.workspace.fs.writeFile(target, binary);
            void vscode.window.showInformationMessage(japanese
                ? `PCG バイナリを書き出しました（${binary.length} バイト）。`
                : `Exported ${binary.length} bytes of PCG data.`);
            return target;
        } catch (error) {
            void vscode.window.showErrorMessage(`X1E: ${error.message}`);
        }
    }

    context.subscriptions.push(vscode.commands.registerCommand("x1e.exportPcgBinary", async () => {
        const input = vscode.window.tabGroups.activeTabGroup.activeTab?.input;
        const uri = input instanceof vscode.TabInputCustom && input.viewType === "x1e.pcg"
            ? input.uri : vscode.window.activeTextEditor?.document.uri;
        if (!uri || !/\.x1pcg$/i.test(uri.path)) {
            void vscode.window.showErrorMessage("Open an .x1pcg file before exporting.");
            return;
        }
        return exportBinary(await vscode.workspace.openTextDocument(uri));
    }));

    const assets = vscode.Uri.joinPath(context.extensionUri, "pcg-editor");
    context.subscriptions.push(vscode.window.registerCustomEditorProvider("x1e.pcg", {
        resolveCustomTextEditor(document, panel) {
            const webview = panel.webview;
            webview.options = { enableScripts: true, localResourceRoots: [assets] };
            const nonce = randomUUID();
            const uri = file => webview.asWebviewUri(vscode.Uri.joinPath(assets, file));
            const bankHeading = japanese ? "文字一覧" : "Character bank";
            const paletteHeading = japanese ? "カラーパレット" : "Color palette";
            const exportLabel = japanese ? "PCG バイナリを書き出す…" : "Export PCG Binary…";
            webview.html = `<!doctype html>
<html lang="${japanese ? "ja" : "en"}"><head><meta charset="UTF-8">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; style-src ${webview.cspSource}; script-src 'nonce-${nonce}'">
<meta name="viewport" content="width=device-width, initial-scale=1">
<link rel="stylesheet" href="${uri("editor.css")}"><title>X1 PCG Editor</title></head>
<body>
<main id="editor">
<section aria-labelledby="bank-heading">
<h1 id="bank-heading">${bankHeading} $00–$FF</h1>
<div id="bank" role="group" aria-labelledby="bank-heading"></div>
</section>
<section aria-labelledby="selected-code">
<header id="glyph-toolbar">
<h2 id="selected-code"></h2>
<button id="export-binary" type="button">${exportLabel}</button>
</header>
<h3 id="palette-heading">${paletteHeading}</h3>
<div id="palette" role="group" aria-labelledby="palette-heading"></div>
<div id="pixels" role="group" aria-labelledby="selected-code"></div>
</section>
</main>
<p id="status" role="status"></p>
<script nonce="${nonce}" src="${uri("editor.js")}"></script>
</body></html>`;

            function refresh() {
                try {
                    void webview.postMessage({ glyphs: parsePcg(document.getText()), colors });
                } catch (error) {
                    void webview.postMessage({ error: error.message });
                }
            }

            const messages = webview.onDidReceiveMessage(message => {
                if (message.type === "ready") {
                    refresh();
                    return;
                }
                if (message.type === "export") {
                    void exportBinary(document);
                    return;
                }
                const { code, index, color } = message;
                if (message.type !== "paint" || !Number.isInteger(code) || code < 0 || code >= 256
                    || !Number.isInteger(index) || index < 0 || index >= 64 ||
                    !Number.isInteger(color) || color < 0 || color >= 8) return;
                const previous = pendingEdits.get(document) ?? Promise.resolve();
                const pending = previous.then(async () => {
                    if (document.isClosed) return;
                    const bank = parsePcg(document.getText());
                    const rows = bank[code];
                    const y = Math.floor(index / 8);
                    const x = index % 8;
                    const row = rows[y];
                    if (row[x] === String(color)) return;
                    rows[y] = row.slice(0, x) + color + row.slice(x + 1);
                    const edit = new vscode.WorkspaceEdit();
                    edit.replace(document.uri, new vscode.Range(document.positionAt(0),
                        document.positionAt(document.getText().length)), serializePcg(bank));
                    if (!await vscode.workspace.applyEdit(edit)) throw new Error("Could not update the PCG document.");
                }).catch(error => vscode.window.showErrorMessage(error.message));
                pendingEdits.set(document, pending);
            });
            const changes = vscode.workspace.onDidChangeTextDocument(event => {
                if (event.document === document) refresh();
            });
            panel.onDidDispose(() => {
                messages.dispose();
                changes.dispose();
            });
        },
    }));
}

module.exports = { registerPcgEditor };
