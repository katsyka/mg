const vscode = require("vscode");
const { execFile } = require("child_process");
const path = require("path");

let mgTerminal = null;

function getOrCreateTerminal(cwd) {
  if (mgTerminal && mgTerminal.exitStatus === undefined) {
    return mgTerminal;
  }
  mgTerminal = vscode.window.createTerminal({ name: "Mountain Goat", cwd });
  return mgTerminal;
}

function checkDocument(doc, diagnostics, explicit) {
  if (!doc || doc.languageId !== "mg" || doc.isUntitled) return;
  const filePath = doc.fileName;

  execFile(
    "mg",
    ["check", "--llm", filePath],
    { cwd: path.dirname(filePath), windowsHide: true },
    (err, _stdout, stderr) => {
      if (err && err.code === "ENOENT") {
        diagnostics.delete(doc.uri);
        if (explicit) {
          vscode.window.showInformationMessage(
            "mg CLI not found in PATH. Run install.ps1 (Windows) or make install (Linux/macOS)."
          );
        }
        return;
      }

      const items = [];
      const lines = (stderr || "").split(/\r?\n/);
      for (const raw of lines) {
        const m = raw.match(/^ERR (.+):(\d+):(\d+) \| (.+)$/);
        if (!m) continue;
        const lineIdx = Math.max(0, parseInt(m[2], 10) - 1);
        const colIdx = Math.max(0, parseInt(m[3], 10) - 1);
        const msg = m[4].replace(/ \| fix: /, " — Try: ");
        const lineText = lineIdx < doc.lineCount ? doc.lineAt(lineIdx).text : "";
        const range = new vscode.Range(
          lineIdx,
          colIdx,
          lineIdx,
          Math.max(colIdx + 1, lineText.length)
        );
        const diag = new vscode.Diagnostic(range, msg, vscode.DiagnosticSeverity.Error);
        diag.source = "mg";
        items.push(diag);
      }

      diagnostics.set(doc.uri, items);
      if (explicit && items.length === 0) {
        vscode.window.showInformationMessage("mg check: ok");
      }
    }
  );
}

function activate(context) {
  const diagnostics = vscode.languages.createDiagnosticCollection("mg");
  context.subscriptions.push(diagnostics);

  const runCmd = vscode.commands.registerCommand("mg.run", async () => {
    const editor = vscode.window.activeTextEditor;
    if (!editor || editor.document.isUntitled) {
      vscode.window.showWarningMessage("Save your .mg file before running.");
      return;
    }
    const doc = editor.document;
    if (doc.isDirty) {
      await doc.save();
    }
    const term = getOrCreateTerminal(path.dirname(doc.fileName));
    term.show(true);
    term.sendText(`mg "${doc.fileName}"`);
  });

  const checkCmd = vscode.commands.registerCommand("mg.check", async () => {
    const editor = vscode.window.activeTextEditor;
    if (!editor || editor.document.isUntitled) return;
    if (editor.document.isDirty) {
      await editor.document.save();
    }
    checkDocument(editor.document, diagnostics, true);
  });

  context.subscriptions.push(
    runCmd,
    checkCmd,
    vscode.workspace.onDidOpenTextDocument((doc) => checkDocument(doc, diagnostics, false)),
    vscode.workspace.onDidSaveTextDocument((doc) => checkDocument(doc, diagnostics, false)),
    vscode.workspace.onDidCloseTextDocument((doc) => diagnostics.delete(doc.uri)),
    vscode.window.onDidCloseTerminal((t) => {
      if (t === mgTerminal) mgTerminal = null;
    })
  );

  for (const doc of vscode.workspace.textDocuments) {
    checkDocument(doc, diagnostics, false);
  }
}

function deactivate() {}

module.exports = { activate, deactivate };
