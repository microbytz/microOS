// tscompile.cjs — compile a .ts file to .js using the vendored TypeScript
// compiler with FULL typechecking (the whole point of TypeScript).
// Usage: node tools/tscompile.cjs <input.ts> <output.js>
// posix/ts/gemini.d.ts is always part of the program (typed gemini globals).
const path = require('path');
const ts = require('./tscomp/node_modules/typescript/lib/typescript.js');

const ROOT = path.dirname(__dirname);
const input = process.argv[2];
const output = process.argv[3];
const dts = path.join(ROOT, 'posix', 'ts', 'gemini.d.ts');

const options = {
    target: ts.ScriptTarget.ES2020,
    module: ts.ModuleKind.None,      // scripts, not modules — QJS evals globals
    strict: true,
    noEmitOnError: true,
    lib: ['lib.es2020.d.ts'],        // no DOM in the OS
    types: [],                       // no @types packages
};

const program = ts.createProgram([input, dts], options);
const diagnostics = ts.getPreEmitDiagnostics(program);
let failed = false;
for (const d of diagnostics) {
    const msg = ts.flattenDiagnosticMessageText(d.messageText, ' ');
    if (d.file) {
        const { line, character } = d.file.getLineAndCharacterOfPosition(d.start);
        console.error(`${path.basename(d.file.fileName)}(${line + 1},${character + 1}): error TS${d.code}: ${msg}`);
    } else {
        console.error(`error TS${d.code}: ${msg}`);
    }
    failed = true;
}
if (!failed) {
    const result = program.emit();
    if (result.emitSkipped) {
        console.error('emit skipped');
        failed = true;
    }
}
if (failed) process.exit(1);

// program.emit writes beside the source by default; with module:none and a
// single file the output is input-with-.js — move it to the requested path.
const fs = require('fs');
const defaultOut = input.replace(/\.ts$/, '.js');
if (path.resolve(defaultOut) !== path.resolve(output)) {
    fs.copyFileSync(defaultOut, output);
    fs.unlinkSync(defaultOut);
}
console.error('[ts] ' + path.basename(input) + ' -> ' + path.basename(output) + ' (typechecked)');
