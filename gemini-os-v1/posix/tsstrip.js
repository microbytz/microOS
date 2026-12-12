// tsstrip.js — TypeScript-to-JavaScript transpiler (type-stripper) written in
// plain ES2020 JavaScript. Runs ON DEVICE under QJS.ELF; also host-testable
// with node. Usage in-OS: qjs tsstrip.js <input.ts> <output.js>
//
// Philosophy (same as Node --experimental-strip-types): types are ERASED,
// not checked — full typechecking belongs to the host pipeline (tsc).
//
// Supported subset:
//   - type annotations on vars/params/returns/properties  (let x: T)
//   - interfaces + type aliases + declare statements      (erased)
//   - generics in declaration positions                   (function f<T>)
//   - generic call sites foo<T>(...)  (heuristic)
//   - as-casts, satisfies, non-null!, optional? in type positions
//   - enums (numeric auto-increment + string members, reverse map for numeric)
//   - access modifiers/readonly/abstract in class bodies, implements clause
//   - import type / export type erased; bare export prefix erased
// Unsupported (documented): constructor parameter properties, namespaces,
//   decorators, JSX, ambient module declarations.

// ---------------- tokenizer ----------------

function tokenize(src) {
    var toks = [];
    var i = 0, n = src.length;
    var isIdCh = function (c) { return /[A-Za-z0-9_$]/.test(c); };
    while (i < n) {
        var c = src[i];
        if (c === ' ' || c === '\t' || c === '\r' || c === '\n') { i++; continue; }
        if (c === '/' && src[i + 1] === '/') {
            while (i < n && src[i] !== '\n') i++;
            continue;
        }
        if (c === '/' && src[i + 1] === '*') {
            i += 2;
            while (i < n && !(src[i] === '*' && src[i + 1] === '/')) i++;
            i += 2;
            continue;
        }
        if (c === '"' || c === "'" || c === '`') {
            var q = c, start = i;
            i++;
            while (i < n && src[i] !== q) {
                if (src[i] === '\\') i++;
                i++;
            }
            i++;
            toks.push({ t: 'str', v: src.slice(start, i), p: start });
            continue;
        }
        if (/[0-9]/.test(c)) {
            var ns = i;
            while (i < n && /[0-9a-fA-FxXoObB._]/.test(src[i])) i++;
            toks.push({ t: 'num', v: src.slice(ns, i), p: ns });
            continue;
        }
        if (/[A-Za-z_$]/.test(c)) {
            var is2 = i;
            while (i < n && isIdCh(src[i])) i++;
            toks.push({ t: 'id', v: src.slice(is2, i), p: is2 });
            continue;
        }
        var three = src.substr(i, 3), two = src.substr(i, 2);
        var m = null;
        var ops3 = ['...', '===', '!==', '**=', '<<=', '>>=', '&&=', '||=', '??='];
        var ops2 = ['=>', '==', '!=', '<=', '>=', '&&', '||', '++', '--', '+=', '-=', '*=', '/=', '%=', '**', '<<', '>>', '?.', '??'];
        for (var oi = 0; oi < ops3.length; oi++) if (three === ops3[oi]) { m = ops3[oi]; break; }
        if (!m) for (var oj = 0; oj < ops2.length; oj++) if (two === ops2[oj]) { m = ops2[oj]; break; }
        if (m) { toks.push({ t: 'punc', v: m, p: i }); i += m.length; continue; }
        toks.push({ t: 'punc', v: c, p: i });
        i++;
    }
    return toks;
}

var MODIFIER_KEYWORDS = {
    'public': 1, 'private': 1, 'protected': 1, 'readonly': 1,
    'abstract': 1, 'static': 1, 'override': 1, 'accessor': 1
};

// ---------------- erasure engine ----------------

function transpile(src) {
    var toks = tokenize(src);
    var n = toks.length;
    var spans = [];

    var closeOf = {};
    var stack = [];
    for (var bi = 0; bi < n; bi++) {
        var bv = toks[bi].v;
        if (bv === '(' || bv === '{' || bv === '[') stack.push(bi);
        else if (bv === ')' || bv === '}' || bv === ']') {
            var open = stack.pop();
            if (open !== undefined) closeOf[open] = bi;
        }
    }

    function endPos(k) { return toks[k].p + toks[k].v.length; }

    function matchAngle(k) {
        var depth = 0;
        for (var j = k; j < n; j++) {
            var v = toks[j].v;
            if (v === '<') depth++;
            else if (v === '>') { depth--; if (depth === 0) return j; }
            else if (v === '>>') { depth -= 2; if (depth <= 0) return j; }
            else if (v === '>>>') { depth -= 3; if (depth <= 0) return j; }
            else if (v === ';' || v === '{' || v === '}' || v === '=' || v === '?' ||
                     v === '&&' || v === '||' || v === '(' || v === ')' ||
                     v === '+=' || v === '-=' || v === 'case' || v === 'return' ||
                     v === '+' || v === '-' || v === '*' || v === '/' || v === '%' ||
                     v === 'instanceof' || v === 'typeof') return undefined;
        }
        return undefined;
    }

    function scanType(k) {
        var expectMore = true;
        while (k < n) {
            var v = toks[k].v;
            if ((v === '<' || v === '(' || v === '[' || v === '{') && expectMore) {
                var close = v === '<' ? matchAngle(k) : closeOf[k];
                if (close === undefined) return k;
                k = close + 1;
                expectMore = false;
                while (k + 1 < n && toks[k].v === '[' && toks[k + 1].v === ']') k += 2;
                continue;
            }
            if (v === '|' || v === '&') { k++; expectMore = true; continue; }
            if (toks[k].t === 'id' || toks[k].t === 'str' || toks[k].t === 'num') {
                k++;
                while (k < n) {
                    if (toks[k].v === '.' && k + 1 < n && toks[k + 1].t === 'id') { k += 2; continue; }
                    if (k + 1 < n && toks[k].v === '[' && toks[k + 1].v === ']') { k += 2; continue; }
                    if (toks[k].v === '<') {
                        var cl3 = matchAngle(k);
                        if (cl3 === undefined) break;
                        k = cl3 + 1;
                        continue;
                    }
                    break;
                }
                expectMore = false;
                continue;
            }
            if (expectMore && (v === '-' || v === '+') && k + 1 < n && toks[k + 1].t === 'num') {
                k++; continue;
            }
            return k;
        }
        return k;
    }

    function braceIsObject(k) {
        if (k === 0) return false;
        var pv = toks[k - 1].v;
        return pv === '(' || pv === ',' || pv === '=' || pv === ':' || pv === '[' ||
            pv === 'return' || pv === '=>' || pv === '?' || pv === '!' ||
            pv === '&&' || pv === '||' || pv === '??' || pv === 'case' ||
            pv === '+' || pv === '-' || pv === '*' || pv === '/' || pv === '%' ||
            pv === 'typeof' || pv === 'void' || pv === 'delete' || pv === 'new' ||
            pv === 'in' || pv === 'of' || pv === 'yield' || pv === 'await' ||
            pv === '...' || pv === ';' || pv === '{';
    }

    function parenIsParams(k) {
        var pv = k > 0 ? toks[k - 1].v : '';
        if (pv === 'function' || pv === 'constructor') return true;
        if (pv === 'if' || pv === 'while' || pv === 'for' || pv === 'switch' ||
            pv === 'catch' || pv === 'return' || pv === 'typeof' || pv === 'new' ||
            pv === 'else' || pv === 'do' || pv === 'with') return false;
        var close = closeOf[k];
        if (close === undefined) return false;
        if (close + 1 < n && toks[close + 1].v === '=>') return true;
        if (close + 1 < n && toks[close + 1].v === ':') {
            var after = scanType(close + 2);
            if (after < n && (toks[after].v === '=>' || toks[after].v === '{')) return true;
        }
        if (close + 1 < n && toks[close + 1].v === '{') {
            if (k > 0 && toks[k - 1].t === 'id') {
                var pp = k > 1 ? toks[k - 2].v : '';
                if (pp === 'function' || pp === 'class' || pp === '{' || pp === '}' ||
                    pp === ';' || k < 2 || pp === '>' || pp === ',' ||
                    MODIFIER_KEYWORDS[pp]) return true;
            }
        }
        return false;
    }

    var frames = [{ kind: 'brace', obj: false, classBody: false, qdepth: 0, declPending: false }];
    function top() { return frames.length ? frames[frames.length - 1] : null; }
    // nearest frame that can hold statement-level declarations
    function declFrame() {
        for (var fi = frames.length - 1; fi >= 0; fi--) {
            var f = frames[fi];
            if (f.kind === 'brace' && !f.obj) return f;
            if (f.kind === 'paren' && f.forParen) return f;
            if (f.kind === 'paren') return null;
        }
        return null;
    }

    var i = 0;
    while (i < n) {
        var tk = toks[i], v = tk.v;
        var fr = top();
        var inStmtArea = !fr || (fr.kind === 'brace' && !fr.obj) ||
                         (fr.kind === 'paren' && fr.forParen);

        if ((v === 'interface' || v === 'type' || v === 'declare') && inStmtArea) {
            var startPos = tk.p;
            if (v === 'interface') {
                var j = i + 1;
                while (j < n && toks[j].v !== '{') {
                    if (toks[j].v === '<') {
                        var clI = matchAngle(j);
                        if (clI === undefined) break;
                        j = clI;
                    }
                    j++;
                }
                if (j < n && toks[j].v === '{') {
                    var cl = closeOf[j];
                    spans.push([startPos, cl !== undefined ? endPos(cl) : endPos(j)]);
                    i = cl !== undefined ? cl + 1 : j + 1;
                    continue;
                }
            } else if (v === 'type') {
                var j2 = i + 1, depth2 = 0;
                while (j2 < n) {
                    var vv = toks[j2].v;
                    if (vv === '<' || vv === '{' || vv === '(' || vv === '[') depth2++;
                    else if (vv === '>' || vv === '}' || vv === ')' || vv === ']') depth2--;
                    if (vv === ';' && depth2 <= 0) break;
                    j2++;
                }
                spans.push([startPos, j2 < n ? endPos(j2) : endPos(n - 1)]);
                i = j2 + 1;
                continue;
            } else {
                var j3 = i + 1;
                while (j3 < n && toks[j3].v !== ';' && toks[j3].v !== '{') j3++;
                if (j3 < n && toks[j3].v === '{') {
                    var cl4 = closeOf[j3];
                    spans.push([startPos, cl4 !== undefined ? endPos(cl4) : endPos(j3)]);
                    i = cl4 !== undefined ? cl4 + 1 : j3 + 1;
                    continue;
                }
                spans.push([startPos, j3 < n ? endPos(j3) : endPos(n - 1)]);
                i = j3 + 1;
                continue;
            }
        }

        if (v === 'enum' && inStmtArea) {
            var nameT = toks[i + 1];
            var braceI = i + 2;
            if (nameT && nameT.t === 'id' && braceI < n && toks[braceI].v === '{') {
                var clE = closeOf[braceI];
                if (clE !== undefined) {
                    var members = [];
                    var seg = [];
                    for (var mi = braceI + 1; mi < clE; mi++) {
                        if (toks[mi].v === ',') {
                            if (seg.length) members.push(seg);
                            seg = [];
                            continue;
                        }
                        seg.push(toks[mi]);
                    }
                    if (seg.length) members.push(seg);
                    var pieces = [];
                    var nextVal = 0;
                    for (var mI = 0; mI < members.length; mI++) {
                        var mts = members[mI];
                        if (!mts.length) continue;
                        var nm = mts[0].v;
                        if (mts[0].t === 'str') nm = mts[0].v.slice(1, -1);
                        var val = null, isStr = false;
                        if (mts.length > 2 && mts[1].v === '=') {
                            if (mts[2].t === 'num') { val = parseInt(mts[2].v, 10); nextVal = val + 1; }
                            else if (mts[2].t === 'str') { val = mts[2].v.slice(1, -1); isStr = true; }
                        } else { val = nextVal++; }
                        if (val !== null) pieces.push({ name: nm, val: val, isStr: isStr });
                    }
                    var gen = 'var ' + nameT.v + ';(function(' + nameT.v + '){';
                    for (var pI = 0; pI < pieces.length; pI++) {
                        var P = pieces[pI];
                        var valLit = P.isStr ? '"' + P.val + '"' : String(P.val);
                        gen += nameT.v + '["' + P.name + '"]=' + valLit + ';';
                        if (!P.isStr) gen += nameT.v + '[' + valLit + ']="' + P.name + '";';
                    }
                    gen += '})(' + nameT.v + '||(' + nameT.v + '={}));';
                    spans.push([tk.p, endPos(clE), gen]);
                    i = clE + 1;
                    continue;
                }
            }
        }

        if (v === 'class' && inStmtArea) {
            var cj = i + 1;
            while (cj < n && toks[cj].v !== '{') {
                if (toks[cj].v === 'implements') {
                    var impStart = toks[cj].p;
                    var kj = cj + 1;
                    while (kj < n && toks[kj].v !== '{') kj++;
                    spans.push([impStart, toks[kj].p]);
                }
                if (toks[cj].v === '<') {
                    var clG = matchAngle(cj);
                    if (clG !== undefined) {
                        spans.push([toks[cj].p, endPos(clG)]);
                        cj = clG;
                    }
                }
                cj++;
            }
            i = cj;
            continue;
        }

        if (v === 'function' && i + 2 < n && toks[i + 1].t === 'id' && toks[i + 2].v === '<') {
            var clF = matchAngle(i + 2);
            if (clF !== undefined) {
                spans.push([toks[i + 2].p, endPos(clF)]);
                i = clF + 1;
                continue;
            }
        }

        if (v === '(') {
            var pvP = i > 0 ? toks[i - 1].v : '';
            frames.push({ kind: 'paren', params: parenIsParams(i), forParen: pvP === 'for', openIdx: i,
                          ctor: pvP === 'constructor', qdepth: 0, declPending: false });
            i++;
            continue;
        }
        if (v === '[') { frames.push({ kind: 'bracket', qdepth: 0, declPending: false }); i++; continue; }
        if (v === '{') {
            var obj = braceIsObject(i);
            var isClassBody = false;
            if (!obj) {
                var bk = i - 1;
                while (bk >= 0 && bk > i - 12) {
                    if (toks[bk].v === 'class') { isClassBody = true; break; }
                    if (toks[bk].v === '{' || toks[bk].v === '}' || toks[bk].v === ';') break;
                    bk--;
                }
            }
            frames.push({ kind: 'brace', obj: obj, classBody: isClassBody, qdepth: 0, declPending: false });
            i++;
            continue;
        }
        if (v === ')' || v === '}' || v === ']') {
            var popped = frames.pop();
            if (v === ')' && popped) {
                if (popped.ctor && popped.openIdx !== undefined) {
                    var props = [];
                    for (var ci = popped.openIdx + 1; ci < i; ci++) {
                        var cv = toks[ci].v;
                        if ((MODIFIER_KEYWORDS[cv] || cv === 'readonly') && ci + 1 < i) {
                            var ni = ci + 1;
                            while (ni < i && (MODIFIER_KEYWORDS[toks[ni].v] || toks[ni].v === 'readonly')) ni++;
                            if (ni < i && toks[ni].t === 'id' &&
                                (toks[ni + 1] && (toks[ni + 1].v === ':' || toks[ni + 1].v === '?' ||
                                 toks[ni + 1].v === ',' || toks[ni + 1].v === '='))) {
                                props.push(toks[ni].v);
                                spans.push([toks[ci].p, endPos(ci)]);
                            }
                        }
                    }
                    if (props.length) {
                        var bIdx = i + 1;
                        while (bIdx < n && toks[bIdx].v !== '{') bIdx++;
                        if (bIdx < n) {
                            var inj = '';
                            for (var pj = 0; pj < props.length; pj++) inj += 'this.' + props[pj] + '=' + props[pj] + ';';
                            spans.push([endPos(bIdx), endPos(bIdx), inj]);
                        }
                    }
                }
                if (i + 1 < n && toks[i + 1].v === ':') {
                    var rEnd = scanType(i + 2);
                    if (rEnd < n && (toks[rEnd].v === '{' || toks[rEnd].v === '=>')) {
                        spans.push([toks[i + 1].p, toks[rEnd].p]);
                        i = rEnd;
                        continue;
                    }
                }
            }
            i++;
            continue;
        }

        if (v === 'let' || v === 'const' || v === 'var') {
            var df0 = declFrame();
            if (df0) df0.declPending = true;
            i++;
            continue;
        }
        if (v === ';') {
            var dfS = declFrame();
            if (dfS) dfS.declPending = false;
            i++;
            continue;
        }

        if (v === ':' ) {
            var ternary = false;
            for (var qi = frames.length - 1; qi >= 0; qi--) {
                if (frames[qi].qdepth > 0) { frames[qi].qdepth--; ternary = true; break; }
                if (frames[qi].kind === 'brace' && frames[qi].obj) break;
            }
            if (ternary) { i++; continue; }
            var erase = false;
            if (fr && fr.kind === 'paren' && fr.params) erase = true;
            else if (fr && fr.kind === 'brace' && fr.classBody) erase = true;
            else if (fr && i > 0 && toks[i - 1].t === 'id' && fr.declPending && !fr.obj &&
                     !(fr.kind === 'paren' && !fr.forParen)) erase = true;
            if (erase) {
                var typeEnd = scanType(i + 1);
                spans.push([tk.p, typeEnd < n ? toks[typeEnd].p : src.length]);
                i = typeEnd;
                continue;
            }
            i++;
            continue;
        }

        if (v === '?' && i + 1 < n && toks[i + 1].v === ':') {
            if ((fr && fr.kind === 'paren' && fr.params) ||
                (fr && fr.kind === 'brace' && fr.classBody)) {
                spans.push([tk.p, tk.p + 1]);
                i++;
                continue;
            }
        }
        if (v === '?') {
            if (fr) fr.qdepth++;
            i++;
            continue;
        }

        if ((v === 'as' || v === 'satisfies') && i + 1 < n && i > 0 &&
            (toks[i - 1].t === 'id' || toks[i - 1].t === 'num' || toks[i - 1].t === 'str' ||
             toks[i - 1].v === ')' || toks[i - 1].v === ']' || toks[i - 1].v === '}')) {
            var aEnd = scanType(i + 1);
            if (aEnd > i + 1) {
                spans.push([tk.p, aEnd < n ? toks[aEnd].p : src.length]);
                i = aEnd;
                continue;
            }
        }

        if (v === '!' && i > 0 && i + 1 < n) {
            var pvT = toks[i - 1];
            if ((pvT.t === 'id' || pvT.v === ')' || pvT.v === ']') &&
                src[tk.p + 1] !== '=') {
                spans.push([tk.p, tk.p + 1]);
                i++;
                continue;
            }
        }

        if (v === 'abstract') {
            if (inStmtArea && i + 1 < n && toks[i + 1].v === 'class') {
                spans.push([tk.p, endPos(i)]);
                i++;
                continue;
            }
            if (fr && fr.kind === 'brace' && fr.classBody) {
                var jA = i;
                while (jA < n && toks[jA].v !== ';' && toks[jA].v !== '{') jA++;
                if (jA < n && toks[jA].v === ';') {
                    spans.push([tk.p, endPos(jA)]);
                    i = jA + 1;
                    continue;
                }
                spans.push([tk.p, endPos(i)]);
                i++;
                continue;
            }
        }

        if (MODIFIER_KEYWORDS[v] && v !== 'static' && i + 1 < n && toks[i + 1].t === 'id') {
            if (fr && fr.kind === 'brace' && fr.classBody) {
                var ppT = i > 0 ? toks[i - 1].v : '';
                if (ppT !== '=' && ppT !== ':' && ppT !== '.') {
                    spans.push([tk.p, endPos(i)]);
                    i++;
                    continue;
                }
            }
        }

        if (v === '<' && i > 0 && toks[i - 1].t === 'id') {
            var clC = matchAngle(i);
            if (clC !== undefined && clC + 1 < n && toks[clC + 1].v === '(') {
                var okG = true;
                for (var gI = i + 1; gI < clC; gI++) {
                    var gv2 = toks[gI].v;
                    if (toks[gI].t === 'id' || toks[gI].t === 'num' || toks[gI].t === 'str' ||
                        gv2 === ',' || gv2 === '.' || gv2 === '[' || gv2 === ']' ||
                        gv2 === '|' || gv2 === '&' || gv2 === '<' || gv2 === '>' ||
                        gv2 === '>>' || gv2 === 'extends') continue;
                    okG = false;
                    break;
                }
                if (okG && clC > i + 1) {
                    spans.push([tk.p, endPos(clC)]);
                    i = clC + 1;
                    continue;
                }
            }
        }

        if (v === 'import' && i + 1 < n && toks[i + 1].v === 'type') {
            var jI = i;
            while (jI < n && toks[jI].v !== ';') jI++;
            spans.push([tk.p, jI < n ? endPos(jI) : endPos(n - 1)]);
            i = jI + 1;
            continue;
        }
        if (v === 'export' && inStmtArea) {
            if (i + 1 < n && toks[i + 1].v === 'type') {
                var jX = i;
                while (jX < n && toks[jX].v !== ';') jX++;
                spans.push([tk.p, jX < n ? endPos(jX) : endPos(n - 1)]);
                i = jX + 1;
                continue;
            }
            if (i + 1 < n && (toks[i + 1].v === 'default' || toks[i + 1].t === 'id' ||
                              toks[i + 1].v === 'function' || toks[i + 1].v === 'class' ||
                              toks[i + 1].v === 'const' || toks[i + 1].v === 'let' ||
                              toks[i + 1].v === 'var' || toks[i + 1].v === 'enum')) {
                var eend = endPos(i);
                if (toks[i + 1].v === 'default') eend = endPos(i + 1);
                spans.push([tk.p, eend]);
                i++;
                continue;
            }
        }

        i++;
    }

    spans.sort(function (a, b) { return a[0] - b[0]; });
    var out = '';
    var pos = 0;
    for (var sI = 0; sI < spans.length; sI++) {
        var sp = spans[sI];
        if (sp[0] < pos) continue;
        out += src.slice(pos, sp[0]);
        if (sp.length > 2) out += sp[2];
        pos = sp[1];
    }
    out += src.slice(pos);
    return out;
}

if (typeof scriptArgs !== 'undefined' && scriptArgs && scriptArgs.length >= 2) {
    var inputPath = scriptArgs[0];
    var outputPath = scriptArgs[1];
    var srcText = gemini.readFile(inputPath);
    if (srcText === null) {
        print('tsstrip: cannot read ' + inputPath);
    } else {
        var js = transpile(srcText);
        if (gemini.writeFile(outputPath, js)) {
            print('tsstrip: wrote ' + outputPath + ' (' + js.length + ' bytes)');
        } else {
            print('tsstrip: cannot write ' + outputPath);
        }
    }
}

if (typeof module !== 'undefined' && module.exports) {
    module.exports = { transpile: transpile };
}
