// Runs t-kb-predict (Solana OS 2.5.2: word suggestions on the keyboard,
// ui.input's {predict = true}, Settings > Predictive text) in the emulator,
// headless, pressing keys through the console and reading the screen from the
// emulated framebuffer:
//   bun firmware/main/lua/tests/kb-predict-run.ts
// Loads web/static/emulator/solana-os.js (bun run emulator), as play-run.ts.
// EMU_DIR=<dir> loads another build. SHOTS=<dir> saves screenshots there (PNG,
// plus .rgba for comparisons) and FRAMES=1 every frame of the typing demo.
// BASELINE=1 runs against a build from before 2.5.2: only the checks that
// hold there (the option is ignored, the plain keyboard is unchanged). With
// BASELINE_SHOTS=<dir> of such a run, the plain keyboard must match it pixel
// for pixel below the status bar.
import { existsSync, mkdirSync, readdirSync, readFileSync, statSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { deflateSync } from 'node:zlib';

const here = import.meta.dir;
const emuDir = process.env.EMU_DIR || join(here, '../../../../web/static/emulator');
const shots = process.env.SHOTS || '';
const baseline = process.env.BASELINE === '1';
const baseShots = process.env.BASELINE_SHOTS || '';
const framesOn = process.env.FRAMES === '1';
if (shots) mkdirSync(join(shots, 'frames'), { recursive: true });

const lines: string[] = [];
const g = globalThis as any;
g.window = globalThis;
g.location = {
    origin: 'http://127.0.0.1:9', href: 'http://127.0.0.1:9/emulator', protocol: 'http:', host: '127.0.0.1:9',
    hostname: '127.0.0.1', pathname: '/emulator', search: '',
};
const nvs = new Map<string, string>();
g.localStorage = {
    getItem: (k: string) => (nvs.has(k) ? nvs.get(k)! : null),
    setItem: (k: string, v: string) => void nvs.set(k, String(v)),
    removeItem: (k: string) => void nvs.delete(k),
    clear: () => nvs.clear(),
    key: (i: number) => [...nvs.keys()][i] ?? null,
    get length() { return nvs.size; },
};
const sleep = (ms: number) => new Promise((r) => setTimeout(r, ms));

const src = readFileSync(join(emuDir, 'solana-os.js'), 'utf8');
const SolanaOS = new Function(src + '; return SolanaOS;')();
const mod = await SolanaOS({
    locateFile: (p: string) => 'file://' + join(emuDir, p),
    print: (l: string) => void lines.push(l),
    printErr: (l: string) => void lines.push(l),
    server: 'http://127.0.0.1:9',
});
const cmd = (l: string) => mod.ccall('emu_console', null, ['string'], [l]);
for (let i = 0; i < 200 && !lines.some((l) => l.includes('console ready')); i++) {
    await sleep(50);
}
await sleep(500);

const mkdirp = (p: string) => {
    let cur = '';
    for (const part of p.split('/').filter(Boolean)) {
        cur += '/' + part;
        try { mod.FS.mkdir(cur); } catch { /* exists */ }
    }
};
const put = (id: string, dir: string) => {
    const dest = `/sdcard/hh/apps/${id}`;
    mkdirp(dest);
    for (const name of readdirSync(dir)) {
        if (!statSync(join(dir, name)).isDirectory()) {
            mod.FS.writeFile(`${dest}/${name}`, readFileSync(join(dir, name)));
        }
    }
};

let failures = 0;
const ok = (cond: boolean, what: string) => {
    console.log(`${cond ? 'ok  ' : 'FAIL'} ${what}`);
    if (!cond) failures++;
};
const since = (mark: number) => lines.slice(mark);
const waitFor = async (re: RegExp, ms: number, mark = 0) => {
    for (let t = 0; t < ms; t += 50) {
        const hit = since(mark).find((l) => re.test(l));
        if (hit) return hit;
        await sleep(50);
    }
    return undefined;
};

// ---- The screen ----
// RGBA bytes, 320 x 240; the status bar (clock, battery) is the top 22 rows.
const W = 320, H = 240, TOP = 22;
const screen = () => {
    const p = mod.ccall('emu_framebuffer', 'number', [], []);
    const px = new Uint8Array(mod.HEAPU8.buffer, p, W * H * 4).slice();
    for (let i = 3; i < px.length; i += 4) px[i] = 255;
    return px;
};
const app = (px: Uint8Array) => px.subarray(TOP * W * 4);
const same = (a: Uint8Array, b: Uint8Array) => a.length === b.length && a.every((v, i) => v === b[i]);
const differ = (a: Uint8Array, b: Uint8Array) => {
    let n = 0;
    for (let i = 0; i < a.length; i += 4) n += a[i] !== b[i] || a[i + 1] !== b[i + 1] || a[i + 2] !== b[i + 2] ? 1 : 0;
    return n;
};
// Pixels unlike the top-left one (the background) between the text field and the
// hint: tens of thousands when the keys are drawn, none when they're not.
const keysDrawn = (px: Uint8Array) => {
    let n = 0;
    for (let y = TOP + 52; y < H - 18; y++) {
        for (let x = 0; x < W; x++) {
            const i = (y * W + x) * 4;
            n += px[i] !== px[TOP * W * 4] || px[i + 1] !== px[TOP * W * 4 + 1] || px[i + 2] !== px[TOP * W * 4 + 2] ? 1 : 0;
        }
    }
    return n;
};
const crcTable = new Uint32Array(256).map((_, n) => {
    let c = n;
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
    return c >>> 0;
});
const crc32 = (b: Uint8Array) => {
    let c = 0xffffffff;
    for (const x of b) c = crcTable[(c ^ x) & 0xff] ^ (c >>> 8);
    return (c ^ 0xffffffff) >>> 0;
};
const png = (px: Uint8Array) => {
    const raw = Buffer.alloc((W * 4 + 1) * H);
    for (let y = 0; y < H; y++) Buffer.from(px.buffer, px.byteOffset + y * W * 4, W * 4).copy(raw, y * (W * 4 + 1) + 1);
    const chunk = (type: string, data: Buffer) => {
        const len = Buffer.alloc(4);
        len.writeUInt32BE(data.length);
        const body = Buffer.concat([Buffer.from(type, 'ascii'), data]);
        const crc = Buffer.alloc(4);
        crc.writeUInt32BE(crc32(body));
        return Buffer.concat([len, body, crc]);
    };
    const ihdr = Buffer.alloc(13);
    ihdr.writeUInt32BE(W, 0);
    ihdr.writeUInt32BE(H, 4);
    ihdr[8] = 8;
    ihdr[9] = 6;
    return Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk('IHDR', ihdr),
        chunk('IDAT', deflateSync(raw)), chunk('IEND', Buffer.alloc(0))]);
};
const shot = async (name: string) => {
    await sleep(300);
    const px = screen();
    if (shots) {
        writeFileSync(join(shots, name + '.png'), png(px));
        writeFileSync(join(shots, name + '.rgba'), px);
    }
    return px;
};
let frameNo = 0, recording = false;
const frame = async () => {
    if (recording && shots) {
        await sleep(120);
        writeFileSync(join(shots, 'frames', `${String(frameNo++).padStart(3, '0')}.png`), png(screen()));
    }
};

// ---- The keyboard, as ui.c lays it out (lower case) ----
const ROWS = ['1234567890', 'qwertyuiop', 'asdfghjkl@', 'zxcvbnm,.-'];
const FN = 4;
let row = 1, col = 0, typedRow = 1, typedCol = 0;
const press = async (k: string) => {
    cmd('key ' + k);
    await sleep(90);
    await frame();
};
const open = async (key: string) => {
    await press(key);
    row = 1; col = 0; typedRow = 1; typedCol = 0;
    await sleep(200);
};
// Moves on the character rows only (never past the number row), then types.
const typeChar = async (ch: string) => {
    const r = ROWS.findIndex((s) => s.includes(ch));
    const c = ROWS[r].indexOf(ch);
    while (row < r) { await press('down'); row++; }
    while (row > r) {
        if (row === FN) col *= 2;   // leaving the 5-key row doubles the column
        await press('up');
        row--;
    }
    const right = (c - col + 10) % 10;
    for (let i = 0; i < (right <= 5 ? right : 10 - right); i++) await press(right <= 5 ? 'right' : 'left');
    col = c;
    await press('select');
    typedRow = row; typedCol = col;
};
const type = async (s: string) => { for (const ch of s) await typeChar(ch); };
const fnKey = async (k: number) => {
    if (row < FN) {
        while (row < FN) { await press('down'); row++; }
        col = Math.floor(col / 2);  // entering the 5-key row halves the column
    }
    const right = (k - col + 5) % 5;
    for (let i = 0; i < (right <= 2 ? right : 5 - right); i++) await press(right <= 2 ? 'right' : 'left');
    col = k;
    await press('select');
};
const space = async () => { await fnKey(2); };
const submit = async () => { await fnKey(4); };
// UP to the suggestions (from a character row: through the number row), the
// i-th one, SELECT; the cursor goes back to the last key typed.
const toSuggestion = async (i: number) => {
    while (row > 0) { await press('up'); row--; }
    await press('up');
    for (let k = 0; k < i; k++) await press('right');
    await press('select');
    row = typedRow; col = typedCol;
};
const result = async (mark: number) => (await waitFor(/t-kb text /, 3000, mark))?.replace(/^.*t-kb text /, '');
// What the firmware's own lookup offers (the "predict" console command).
const offers = async (prefix: string) => {
    const mark = lines.length;
    cmd('predict ' + prefix);
    const l = await waitFor(new RegExp(`^${prefix}\\s+\\d+ us`), 2000, mark);
    return l ? l.trim().split(/\s+/).slice(3).filter((w) => w !== '-') : [];
};

put('t-kb-predict', join(here, 't-kb-predict'));
const runApp = async () => {
    const mark = lines.length;
    cmd('lua run t-kb-predict');
    ok(!!(await waitFor(/t-kb ready/, 8000, mark)), 't-kb-predict started');
    await sleep(300);
};
await runApp();

// ---- 1. The plain keyboard: what every app had before ----
let mark = lines.length;
await open('left');
const plainEmpty = await shot('kb-plain-dark');
ok(keysDrawn(plainEmpty) > 10000, `plain keyboard: keys on screen (${keysDrawn(plainEmpty)} px)`);
await type('gm');
const plainGm = await shot('kb-plain-gm-dark');
await submit();
ok((await result(mark)) === '[gm]', 'plain keyboard: typed "gm", OK returns it');
mark = lines.length;
await open('left');
await press('back');
ok((await result(mark)) === 'nil', 'plain keyboard: CANCEL on empty text cancels (nil)');

// ---- 2. {predict = true} where the feature is missing or off: the same keyboard ----
mark = lines.length;
await open('select');
const askedEmpty = await shot(baseline ? 'kb-asked-baseline-dark' : 'kb-predict-empty-dark');
if (baseline) {
    ok(same(app(askedEmpty), app(plainEmpty)), 'before 2.5.2 {predict = true} is ignored: the plain keyboard');
}
await type('so');
const askedSo = await shot(baseline ? 'kb-asked-so-baseline-dark' : 'kb-predict-so-dark');
if (!baseline) {
    ok(!same(app(askedSo), app(plainGm)), 'with {predict = true} the keyboard shows a suggestion row');
    ok(keysDrawn(askedEmpty) > 10000 && keysDrawn(askedSo) > 10000,
       `with {predict = true}: keys on screen (${keysDrawn(askedEmpty)} px empty, ${keysDrawn(askedSo)} px with suggestions)`);
}
for (let i = 0; i < 3; i++) await press('back');   // "so": two letters, then cancel
await result(mark);

if (baseShots && !baseline) {
    const b1 = new Uint8Array(readFileSync(join(baseShots, 'kb-plain-dark.rgba')));
    const b2 = new Uint8Array(readFileSync(join(baseShots, 'kb-plain-gm-dark.rgba')));
    ok(same(app(plainEmpty), app(b1)), `plain keyboard matches 2.5.1 pixel for pixel (${differ(app(plainEmpty), app(b1))} px differ)`);
    ok(same(app(plainGm), app(b2)), `plain keyboard with "gm" matches 2.5.1 (${differ(app(plainGm), app(b2))} px differ)`);
}

if (!baseline) {
    // ---- 3. Suggestions ----
    const so = await offers('so');
    ok(so.includes('Solana'), `"so" offers Solana (${so.join(' ')})`);
    const sol = await offers('sol');
    ok(sol[0] === 'Solana', `"sol" offers Solana first (${sol.join(' ')})`);
    mark = lines.length;
    await open('select');
    await type('sol');
    while (row > 0) { await press('up'); row--; }
    await press('up');
    await shot('kb-predict-focus-dark');
    await press('select');
    row = typedRow; col = typedCol;
    await shot('kb-predict-accepted-dark');
    await submit();
    ok((await result(mark)) === '[Solana]', 'SELECT on a suggestion: "sol" -> "Solana", OK drops the space after it');

    // Case: a capital first letter capitalises the word.
    const wal = await offers('wal');
    mark = lines.length;
    await open('select');
    await fnKey(0);             // ABC: upper case
    await typeChar('w');        // (the upper-case set has the same keys)
    await fnKey(0);             // back to lower case
    await type('al');
    await toSuggestion(0);
    await submit();
    const walCap = wal[0][0].toUpperCase() + wal[0].slice(1);
    ok((await result(mark)) === `[${walCap}]`, `"Wal" -> "${walCap}"`);

    // Punctuation right after a suggestion takes the place of its space.
    mark = lines.length;
    await open('select');
    await type('gm');
    await space();
    await type('wal');
    await toSuggestion(0);
    await type('.');
    await submit();
    ok((await result(mark)) === `[gm ${wal[0]}.]`, `"gm wal" + suggestion + "." -> "gm ${wal[0]}."`);

    // A second word, and the space kept when more is typed.
    const th = await offers('th');
    mark = lines.length;
    await open('select');
    await type('th');
    await toSuggestion(1);
    await type('x');
    await submit();
    ok((await result(mark)) === `[${th[1]} x]`, `second suggestion, then a letter: "${th[1]} x"`);

    // Unknown words: no suggestions, UP from the number row goes to the bottom row as before.
    ok((await offers('xq')).length === 0, '"xq" has no suggestions');
    mark = lines.length;
    await open('select');
    await type('xq');
    const noSug = await shot('kb-predict-unknown-dark');
    while (row > 0) { await press('up'); row--; }
    await press('up');          // no suggestions: to the bottom row
    row = FN; col = Math.floor(col / 2);
    await submit();
    ok((await result(mark)) === '[xq]', 'unknown word typed as is; UP past the number row reaches OK\'s row');
    void noSug;

    // CANCEL on the suggestion row deletes a letter and the suggestions follow.
    mark = lines.length;
    await open('select');
    await type('sol');
    while (row > 0) { await press('up'); row--; }
    await press('up');
    await press('back');        // "so": still suggestions, still on the row
    await press('select');      // the first suggestion for "so"
    row = typedRow; col = typedCol;
    await submit();
    ok((await result(mark)) === `[${so[0]}]`, `CANCEL on the suggestions: "sol" -> "so", then "${so[0]}"`);

    // Room: a 6-byte field offers only what fits, and the space only if it fits.
    const tra = await offers('tra');
    mark = lines.length;
    await open('right');
    await type('tra');
    await shot('kb-predict-max6-dark');
    await toSuggestion(0);
    await submit();
    const got6 = (await result(mark)) ?? '';
    ok(got6.length - 2 <= 6 && got6.startsWith('[tra') && got6 !== '[tra]', `max 6: "tra" -> ${got6} (unbounded: ${tra.join(' ')})`);
    // The word and its space fill the field: a letter that doesn't fit changes
    // nothing, so OK still drops the space and punctuation still replaces it
    // (review of #31).
    const w6 = got6.slice(1, -1);
    if (w6.length === 5) {
        mark = lines.length;
        await open('right');
        await type('tra');
        await toSuggestion(0);
        await type('x');
        await submit();
        ok((await result(mark)) === `[${w6}]`, `max 6 full: a rejected letter, then OK -> "${w6}" (no trailing space)`);
        mark = lines.length;
        await open('right');
        await type('tra');
        await toSuggestion(0);
        await type('x');
        await type('.');
        await submit();
        ok((await result(mark)) === `[${w6}.]`, `max 6 full: a rejected letter, then "." -> "${w6}."`);
    } else {
        ok(true, `max 6 full: skipped ("${w6}" doesn't fill the field)`);
    }

    // A bad options value is an error, and no dialog stays open.
    mark = lines.length;
    await press('down');
    ok(!!(await waitFor(/t-kb bad opts: .*table expected/, 2000, mark)), 'ui.input with a non-table 4th argument: an error');
    mark = lines.length;
    await open('left');
    await type('a');
    await submit();
    ok((await result(mark)) === '[a]', 'the app still opens a keyboard afterwards');

    // Demo (FRAMES=1 records it): each word typed until it is offered, then picked.
    const typeWord = async (word: string, last: boolean) => {
        for (let k = 1; k <= word.length; k++) {
            await typeChar(word[k - 1].toLowerCase());
            const i = k < word.length ? (await offers(word.slice(0, k).toLowerCase()))
                .findIndex((w) => w.toLowerCase() === word.toLowerCase()) : -1;
            if (i >= 0) {
                await toSuggestion(i);
                return k;
            }
        }
        if (!last) await space();
        return word.length;
    };
    mark = lines.length;
    recording = framesOn;
    await open('select');
    await frame();
    const typed: number[] = [];
    const words = ['gm', 'Breakpoint', 'friends'];
    for (const w of words) typed.push(await typeWord(w, w === words[words.length - 1]));
    await type('.');
    await shot('kb-predict-demo-dark');
    await submit();
    recording = false;
    const demo = await result(mark);
    ok(demo === '[gm Breakpoint friends.]', `demo sentence typed with suggestions: ${demo} (letters typed per word: ${typed.join(', ')})`);

    // ---- 4. Settings > Predictive text ----
    cmd('open settings');
    await sleep(800);
    for (let i = 0; i < 3; i++) await press('down');
    await shot('settings-predict-on-dark');
    await press('select');      // off
    await shot('settings-predict-off-dark');
    const saved = [...nvs.values()].some((v) => /predict/.test(v));
    ok(saved, 'the setting is saved in NVS ("settings"/"predict")');
    await press('back');
    await sleep(500);
    await runApp();
    mark = lines.length;
    await open('select');
    await type('gm');
    const offGm = await shot('kb-predict-setting-off-dark');
    ok(same(app(offGm), app(plainGm)), 'setting off: {predict = true} shows the plain keyboard, pixel for pixel');
    await submit();
    ok((await result(mark)) === '[gm]', 'setting off: typing works as before');

    // Back on, then the light theme.
    cmd('open settings');
    await sleep(800);
    for (let i = 0; i < 3; i++) await press('down');
    await press('select');      // on
    for (let i = 0; i < 3; i++) await press('up');
    await press('select');      // theme: light
    await sleep(800);
    for (let i = 0; i < 3; i++) await press('down');
    await shot('settings-predict-on-light');
    await press('back');
    await sleep(500);
    await runApp();
    await open('left');
    await shot('kb-plain-light');
    await press('back');
    await open('select');
    await type('so');
    await shot('kb-predict-so-light');
    while (row > 0) { await press('up'); row--; }
    await press('up');
    await shot('kb-predict-focus-light');
    for (let i = 0; i < 3; i++) await press('back');   // "so", then cancel
    await sleep(300);

    // ---- 5. The App Store search asks for suggestions; Wi-Fi passwords don't ----
    // (store_app.c and wifi_app.c: checked in review, not driven here: both need the server.)

    // ---- 6. Lookup time in this emulator (wasm; the badge's numbers come from its console) ----
    mark = lines.length;
    cmd('predict bench');
    const bench = await waitFor(/^predict: \d+ words/, 3000, mark);
    console.log('     ' + bench);
}

if (baseline) {
    ok(true, 'baseline run done');
}
console.log(failures ? `${failures} FAILED` : 'all ok');
process.exit(failures ? 1 : 0);
