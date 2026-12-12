// On-device TypeScript compilation boot test driver.
// 1. loads TSSTRIP.JS (the type-stripper) and evals it — sloppy eval leaks
//    its top-level function declarations (tokenize/transpile) as globals
// 2. strips TSDEMO.TS, writes the output to /APPDATA (write-path proof)
// 3. evals the stripped output — the type-level demo markers must print
gemini.sleepMs(1);  // resets the runaway-script interrupt counter
var stripSrc = gemini.readFile('/APPS/TSSTRIP.JS');
if (stripSrc === null) {
    print('tscomp: FAIL no tsstrip');
} else {
    eval(stripSrc);
    var ts = gemini.readFile('/APPS/TSDEMO.TS');
    if (ts === null) {
        print('tscomp: FAIL no tsdemo');
    } else {
        var js = transpile(ts);
        print('tscomp: stripped ' + ts.length + ' -> ' + js.length + ' bytes');
        if (gemini.writeFile('/APPDATA/TSDEMO.JS', js)) {
            var back = gemini.readFile('/APPDATA/TSDEMO.JS');
            print('tscomp: writefile ok ' + (back !== null && back.length === js.length));
        } else {
            print('tscomp: FAIL writefile');
        }
        eval(js);
        print('tscomp: done');
    }
}
