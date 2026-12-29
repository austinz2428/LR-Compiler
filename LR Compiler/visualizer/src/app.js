const $ = (id) => document.getElementById(id);
const SVG = "http://www.w3.org/2000/svg";
const calm = matchMedia("(prefers-reduced-motion: reduce)");
const el = (tag, props = {}, ...kids) => {
  const node = Object.assign(document.createElement(tag), props);
  node.append(...kids.filter((k) => k != null));
  return node;
};
const svg = (tag, attributes = {}, ...kids) => {
  const node = document.createElementNS(SVG, tag);
  for (const [k, v] of Object.entries(attributes)) node.setAttribute(k, v);
  node.append(...kids);
  return node;
};

// ── The C++ engine ──────────────────────────────────────────────────────────

const bytes = Uint8Array.from(atob($("engine").textContent), (c) => c.charCodeAt(0));
// The engine reads no files and prints nothing, so its system calls can do nothing.
const system = new Proxy({}, { get: () => () => 0 });
const { instance } = await WebAssembly.instantiate(bytes, { wasi_snapshot_preview1: system });
const engine = instance.exports;
engine._initialize?.();

function call(name, text) {
  const data = new TextEncoder().encode(text.replaceAll("\0", " "));
  const at = engine.allocate(data.length + 1);
  const memory = new Uint8Array(engine.memory.buffer);
  memory.set(data, at);
  memory[at + data.length] = 0;
  const from = engine[name](at);
  const result = new Uint8Array(engine.memory.buffer);
  const json = new TextDecoder().decode(result.subarray(from, result.indexOf(0, from)));
  engine.release(at);
  return JSON.parse(json);
}

// ── State ───────────────────────────────────────────────────────────────────

const languages = JSON.parse($("language-data").textContent).map((l) => ({ ...l, original: l.grammar, working: l.grammar, input: l.example }));
let language = languages[0];
let table = null, parse = null, step = 0, picked = null, timer = 0;

const name = (symbol) => table.symbols[symbol];
const shown = (symbol) => (symbol === table.end ? "the end" : name(symbol));
const list = (words) => (words.length < 2 ? words.join("") : `${words.slice(0, -1).join(", ")} or ${words.at(-1)}`);
const rule = (r) => `${name(table.rules[r].left)} → ${table.rules[r].right.map(name).join(" ") || "empty"}`;

function loadGrammar() {
  let next = call("build", language.grammar);
  const wrong = next.error;
  $("grammar-error").hidden = !wrong;
  $("conflicts").hidden = Boolean(wrong);
  $("restore").hidden = language.grammar === language.original;
  if (wrong) {
    // Keep showing the last rules that worked while these are being fixed.
    $("grammar-error").textContent = (next.line ? `Line ${next.line}. ` : "") + wrong;
    setEditing(true);
    next = call("build", language.working);
    if (table) return;
  } else {
    language.working = language.grammar;
  }
  table = next;
  picked = null;
  drawRules();
  drawTable();
  loadInput();
}

function loadInput(from = "end") {
  pause();
  parse = call("run", language.input);
  layoutTree();
  layoutMade();
  const verdict = $("verdict");
  verdict.textContent = parse.accepted ? "Accepted" : "Rejected";
  verdict.className = `verdict ${parse.accepted ? "yes" : "no"}`;
  $("seek").max = parse.steps.length;
  show(from === "end" ? parse.steps.length : 0);
}

function show(k) {
  step = Math.max(0, Math.min(parse.steps.length, k));
  picked = null;
  drawTree();
  drawStory();
  drawStack();
  drawMade();
  drawTicks();
  drawState();
  drawMarks();
  const used = parse.steps[step - 1]?.action.match(/^r(\d+)/)?.[1];
  for (const item of $("rules").children) {
    const on = item.dataset.rule === used;
    if (on && !item.classList.contains("used")) reveal(item, document.querySelector(".rules"));
    item.classList.toggle("used", on);
  }
  $("back").disabled = step === 0;
  $("next").disabled = step === parse.steps.length;
  $("play").disabled = !parse.steps.length;
  $("seek").value = step;
  $("seek").setAttribute("aria-valuetext", `Step ${step} of ${parse.steps.length}`);
  $("count").textContent = `${step} of ${parse.steps.length}`;
}

/** Scroll a panel just enough to show something, without moving the page. */
function reveal(item, box, top = 0, left = 0) {
  const a = item.getBoundingClientRect(), b = box.getBoundingClientRect();
  if (a.top < b.top + top) box.scrollTop -= b.top + top - a.top + 6;
  else if (a.bottom > b.bottom) box.scrollTop += a.bottom - b.bottom + 14;
  if (a.left < b.left + left) box.scrollLeft -= b.left + left - a.left + 14;
  else if (a.right > b.right) box.scrollLeft += a.right - b.right + 14;
}

// ── Rules, conflicts and the current state ──────────────────────────────────

function drawRules() {
  $("rules").replaceChildren(...table.rules.slice(1).map((_, i) => {
    const item = el("li", {}, el("span", { textContent: i + 1 }), rule(i + 1), table.rules[i + 1].code ? el("small", { textContent: table.rules[i + 1].code }) : null);
    item.dataset.rule = i + 1;
    return item;
  }));
  const say = (action) => (action[0] === "s" ? `shift to state ${action.slice(1)}` : action === "acc" ? "accept" : `reduce by rule ${action.slice(1)}`);
  const extra = table.conflicts.length - 4;
  $("conflicts").replaceChildren(
    ...table.conflicts.slice(0, 4).map((c) => el("button", {
      type: "button", className: "conflict", onclick: () => pick(c.state, c.symbol),
      textContent: `Conflict in state ${c.state} on ${shown(c.symbol)}: ${list(c.choices.map(say))}. The first is used.`,
    })),
    ...(extra > 0 ? [el("p", { className: "problem", textContent: `${extra} more ${extra === 1 ? "conflict" : "conflicts"}, underlined in the table.` })] : []));
}

function drawState() {
  const state = picked ?? (parse.steps[step - 1]?.stack ?? [0]).at(-1);
  $("items-title").textContent = `State ${state}`;
  $("items").replaceChildren(...table.states[state].items.map(([r, dot, ahead]) => {
    const right = table.rules[r].right.map(name);
    const done = dot === right.length;
    return el("li", {}, `${name(table.rules[r].left)} → ${right.slice(0, dot).join(" ")}`, el("i"), right.slice(dot).join(" "),
      done && r ? el("small", { textContent: `Finished. Reduce before ${ahead.map((a) => (a === table.end ? "end" : name(a))).join("  ")}` }) : null);
  }));
  for (const row of $("table").tBodies[0].rows) row.classList.toggle("here", Number(row.dataset.state) === state);
}

function pick(state, symbol) {
  pause();
  picked = state;
  drawState();
  $("marks").replaceChildren();
  const cell = symbol == null ? null : cellOf(state, symbol);
  if (cell) circle(cell, "var(--reduce)");
  reveal(cell ?? $("table").tBodies[0].rows[state], $("scroll"), 30, 50);
}

// ── The table ───────────────────────────────────────────────────────────────

function drawTable() {
  const columns = [...table.terminals, ...table.nonterminals];
  const divide = (s) => (s === table.nonterminals[0] ? "divide" : "");
  const split = new Set(table.conflicts.map((c) => `${c.state},${c.symbol}`));
  const head = el("tr", {}, el("th", { scope: "col", textContent: "State" }), ...columns.map((s) => el("th", { scope: "col", textContent: name(s), className: divide(s) })));
  const body = table.states.map((state, i) => {
    const row = el("tr", {}, el("th", { scope: "row" }, el("button", { type: "button", textContent: i, ariaLabel: `Show state ${i}`, onclick: () => pick(i) })),
      ...columns.map((s) => {
        const action = state.cells[s] ?? "";
        const kind = { s: "s", r: "r", a: "a" }[action[0]] ?? "";
        return el("td", { textContent: action, className: `${kind} ${divide(s)} ${split.has(`${i},${s}`) ? "split" : ""}` });
      }));
    row.dataset.state = i;
    return row;
  });
  $("table").replaceChildren(el("thead", {}, head), el("tbody", {}, ...body));
  table.columns = new Map(columns.map((s, i) => [s, i + 1]));
  $("scroll").scrollTo(0, 0);
}

const cellOf = (state, symbol) => $("table").tBodies[0].rows[state].cells[table.columns.get(symbol)];

/** Circle a cell the way you would with a pencil: slightly tilted, ends overlapping. */
function circle(cell, color, delay = 0) {
  const x = cell.offsetLeft + cell.offsetWidth / 2, y = cell.offsetTop + cell.offsetHeight / 2;
  const w = 25, h = 14;
  const path = svg("path", {
    pathLength: 1, stroke: color,
    d: `M${x - w * .5} ${y - h * .9}C${x + w * .5} ${y - h * 1.35} ${x + w * 1.15} ${y - h * .5} ${x + w} ${y + h * .1}C${x + w * .85} ${y + h * 1.1} ${x - w * .6} ${y + h * 1.25} ${x - w * .95} ${y + h * .35}C${x - w * 1.2} ${y - h * .45} ${x - w * .4} ${y - h * 1.1} ${x + w * .25} ${y - h * 1.02}`,
  });
  path.style.animationDelay = `${delay}s`;
  $("marks").append(path);
}

function drawMarks() {
  $("marks").replaceChildren();
  const s = parse.steps[step - 1];
  if (!s) return;
  const symbol = parse.tokens[s.position].symbol;
  const cell = cellOf(s.state, symbol);
  circle(cell, { s: "var(--shift)", a: "var(--accept)" }[s.action[0]] ?? "var(--reduce)");
  if (s.action[0] === "r") {
    const second = cellOf(s.stack.at(-2), parse.nodes[s.node].symbol);
    reveal(second, $("scroll"), 30, 50);
    circle(second, "var(--ink)", timer ? .12 : .2);
  }
  reveal(cell, $("scroll"), 30, 50);
}

// ── The story of each step ──────────────────────────────────────────────────

function drawStory() {
  const code = (text, kind = "") => el("code", { textContent: text, className: kind });
  const s = parse.steps[step - 1];
  let words;
  if (!parse.steps.length) {
    words = [parse.error];
  } else if (!s) {
    words = ["Start with only state 0 on the stack."];
  } else {
    const token = parse.tokens[s.position];
    const next = token.symbol === table.end ? "at the end" : ["with ", code(token.text), " next"];
    const lead = [`State ${s.state}, `, ...[next].flat(), ": "];
    if (s.action[0] === "s") words = [...lead, code("shift", "s"), " it and go to state ", code(s.action.slice(1)), "."];
    else if (s.action[0] === "r") words = [...lead, code("reduce", "r"), " by rule ", code(s.action.slice(1)), ", ", code(rule(+s.action.slice(1))), `. From state ${s.stack.at(-2)}, `, code(name(parse.nodes[s.node].symbol)), " leads to state ", code(s.stack.at(-1)), "."];
    else if (s.action === "acc") words = [...lead, code("accept", "a"), ". The whole string follows the rules."];
    else words = [...lead, code("no entry", "r"), `. Expected ${list(parse.expected)}.`];
    if (step === parse.steps.length && !parse.accepted && s.action) words = [parse.error];
  }
  $("story").replaceChildren(...words);
}

function drawStack() {
  const s = parse.steps[step - 1];
  const states = s?.stack ?? [0];
  $("stack").replaceChildren(...states.map((state, i) =>
    el("span", {}, i ? name(parse.nodes[s.nodes[i - 1]].symbol) : null, el("small", { textContent: state }))));
  $("stack").scrollLeft = 1e6;
}

// ── The code it compiles to, filled in as rules are reduced ─────────────────

function layoutMade() {
  const runs = table.rules.some((r) => r.code);
  $("bottom").classList.toggle("runs", runs);
  $("made").hidden = !runs;
  $("code").replaceChildren(...parse.code.map(([word, argument, node], i) => {
    const line = el("li", {}, el("span", { textContent: i }), el("b", { textContent: `${word} ${argument}` }));
    line.dataset.node = node;
    return line;
  }));
}

function drawMade() {
  if ($("made").hidden) return;
  const newest = parse.steps[step - 1]?.node ?? -1;
  const made = parse.steps.slice(0, step).reduce((n, s) => Math.max(n, s.node), -1);
  let fresh = null;
  for (const line of $("code").children) {
    const node = Number(line.dataset.node);
    line.classList.toggle("later", node > made);
    line.classList.toggle("fresh", node === newest);
    if (node === newest) fresh ??= line;
  }
  if (fresh) reveal(fresh, $("code"));

  const out = $("output"), done = step === parse.steps.length;
  const show = (text, kind) => { out.textContent = text; out.className = kind; };
  if (!done) show("Runs when the string is accepted", "quiet");
  else if (!parse.accepted) show("Nothing to run", "quiet");
  else if (parse.runError) show([...parse.output, parse.runError].join("\n"), "wrong");
  else if (!parse.output.length) show("It ran and printed nothing", "quiet");
  else show(parse.output.join("\n"), parse.output.length > 1 || parse.output[0].length > 14 ? "many" : "");
}

// ── The tree. Every node keeps its place for the whole parse. ───────────────

const NODE_H = 30;
let tree = null;

function layoutTree() {
  const root = $("tree");
  root.replaceChildren();
  tree = null;
  if (!parse.steps.length) return;

  // Leaves in final order: what ended up on the stack, then whatever was never read.
  const last = parse.steps.at(-1);
  const leaves = [], height = new Map(), order = [];
  const walk = [...last.nodes].reverse().map((n) => [n, false]);
  while (walk.length) {
    const [n, done] = walk.pop();
    const node = parse.nodes[n];
    if (done) {
      height.set(n, 1 + Math.max(0, ...node.children.map((c) => height.get(c))));
      order.push(n);
    } else if (!node.children.length) {
      leaves.push({ node: n, token: node.token });
      height.set(n, node.token < 0 ? 1 : 0);
      order.push(n);
    } else {
      walk.push([n, true], ...[...node.children].reverse().map((c) => [c, false]));
    }
  }
  for (let t = last.position; t < parse.tokens.length; t++) leaves.push({ node: -1, token: t });

  const label = (leaf) => (leaf.token < 0 ? "empty" : leaf.token === parse.tokens.length - 1 ? "end" : parse.tokens[leaf.token].text);
  const wide = (text) => Math.max(30, [...text].length * 9.1 + 16);
  const levels = Math.max(1, ...height.values());
  const stage = $("stage");
  const room = { w: stage.clientWidth - 48, h: stage.clientHeight - 40 };
  const widths = leaves.map((l) => Math.max(wide(label(l)), l.node >= 0 && l.token < 0 ? wide(name(parse.nodes[l.node].symbol)) : 0) + 14);
  const total = widths.reduce((a, b) => a + b, 0);
  const spare = Math.max(0, Math.min(room.w - total, leaves.length * 46)) / leaves.length;
  const row = Math.max(40, Math.min(74, (room.h - NODE_H) / levels));
  const W = total + spare * leaves.length, H = levels * row + NODE_H + 24;

  const x = new Map(), tokenX = [], base = H - NODE_H / 2 - 10;
  let at = 0;
  leaves.forEach((leaf, i) => {
    const middle = at + (widths[i] + spare) / 2;
    at += widths[i] + spare;
    if (leaf.token >= 0) tokenX[leaf.token] = { x: middle, w: widths[i] + spare };
    if (leaf.node >= 0) x.set(leaf.node, middle);
  });
  for (const n of order) {
    const kids = parse.nodes[n].children;
    if (kids.length) x.set(n, (x.get(kids[0]) + x.get(kids.at(-1))) / 2);
  }

  const lines = svg("g"), boxes = svg("g");
  const box = (text) => {
    const w = wide(text);
    return svg("g", { class: "gone" }, svg("rect", { x: -w / 2, y: -NODE_H / 2, width: w, height: NODE_H, rx: 5 }), svg("text", { y: 1 }, text));
  };
  tree = { nodes: new Map(), tokens: [], links: [], base, tokenX };
  for (const n of order) {
    const node = parse.nodes[n];
    if (node.token >= 0) continue;
    const y = base - height.get(n) * row;
    const group = box(name(node.symbol));
    tree.nodes.set(n, { group, x: x.get(n), y, low: node.children.length ? y + row * .6 : base - row * .4 });
    boxes.append(group);
    if (!node.children.length) {
      const mark = svg("text", { x: x.get(n), y: base, class: "void gone" }, "empty");
      const line = svg("path", { pathLength: 1, class: "gone", d: `M${x.get(n)} ${y + NODE_H / 2}V${base - 10}` });
      boxes.append(mark);
      lines.append(line);
      tree.links.push({ line, parent: n }, { line: mark, parent: n });
    }
    for (const c of node.children) {
      const cy = base - height.get(c) * row, top = y + NODE_H / 2, bottom = cy - NODE_H / 2;
      const middle = top + Math.min(row * .5, (bottom - top) / 2 + 4);
      const line = svg("path", { pathLength: 1, class: "gone", d: `M${x.get(n)} ${top}C${x.get(n)} ${middle} ${x.get(c)} ${top} ${x.get(c)} ${Math.min(bottom, top + row * .7)}V${bottom}` });
      lines.append(line);
      tree.links.push({ line, parent: n });
    }
  }
  parse.tokens.forEach((token, t) => {
    const group = box(t === parse.tokens.length - 1 ? "end" : token.text);
    group.style.transform = `translate(${tokenX[t].x}px, ${base}px)`;
    tree.tokens.push(group);
    boxes.append(group);
  });
  tree.head = svg("g", { class: "head" }, svg("line", { y1: base - NODE_H / 2 - 9, y2: base + NODE_H / 2 + 9 }));
  root.append(lines, boxes, tree.head);

  // Shrink to fit, but keep the letters readable: past that point, scroll.
  const scale = Math.min(1, Math.max(.62, Math.min(room.w / W, (room.h + 30) / H)));
  root.setAttribute("viewBox", `0 0 ${W} ${H}`);
  root.setAttribute("width", W * scale);
  root.setAttribute("height", H * scale);
  root.style.marginTop = `${Math.max(8, stage.clientHeight - H * scale - 4)}px`;
  tree.scale = scale;
}

function drawTree() {
  if (!tree) return;
  const s = parse.steps[step - 1];
  const top = new Set(s?.nodes ?? []);
  const newest = s?.node ?? -1;
  const read = s ? s.position + (s.action[0] === "s" ? 1 : 0) : 0;
  const newestKind = s?.action[0] === "s" ? "shift" : "reduce";
  const made = parse.steps.slice(0, step).reduce((n, st) => Math.max(n, st.node), -1);
  const won = s?.action === "acc";

  const tokenNode = new Map();
  parse.nodes.forEach((node, n) => node.token >= 0 && tokenNode.set(node.token, n));
  tree.tokens.forEach((group, t) => {
    const n = tokenNode.get(t);
    const here = t < read;
    const bad = s && !s.action && t === s.position;
    group.setAttribute("class", bad ? "bad" : !here ? "" : n === newest ? "fresh shift" : top.has(n) ? "top" : "kept");
  });
  for (const [n, node] of tree.nodes) {
    const here = n <= made;
    node.group.setAttribute("class", !here ? "gone" : won && top.has(n) ? "won" : n === newest ? `fresh ${newestKind}` : top.has(n) ? "top" : "kept");
    node.group.style.transform = `translate(${node.x}px, ${here ? node.y : node.low}px)`;
  }
  for (const { line, parent } of tree.links) line.classList.toggle("gone", parent > made);
  const spot = tree.tokenX[Math.min(read, parse.tokens.length - 1)];
  tree.head.style.transform = `translateX(${spot.x - spot.w / 2}px)`;

  // Follow the action when the tree is larger than its window.
  const stage = $("stage");
  const eye = won ? s.nodes[0] : newest;
  const focus = tree.nodes.has(eye) ? tree.nodes.get(eye) : { x: spot.x, y: tree.base };
  const behavior = calm.matches || !timer ? "auto" : "smooth";
  stage.scrollTo({
    left: focus.x * tree.scale - stage.clientWidth / 2,
    top: focus.y * tree.scale - stage.clientHeight * .4, behavior,
  });
  $("tree").setAttribute("aria-label", won ? "Finished parse tree" : `Parse tree after step ${step}`);
}

// ── Timeline and playing ────────────────────────────────────────────────────

function drawTicks() {
  const canvas = $("ticks"), scale = devicePixelRatio || 1;
  const w = canvas.clientWidth, h = canvas.clientHeight, n = parse.steps.length;
  canvas.width = w * scale;
  canvas.height = h * scale;
  const g = canvas.getContext("2d"), css = getComputedStyle(document.documentElement);
  const color = (v) => css.getPropertyValue(v);
  g.scale(scale, scale);
  // The range thumb travels from half its width inside each end; match that.
  const xOf = (k) => 8 + (n ? k / n : 0) * (w - 16);
  const gap = n ? (w - 16) / n : w;
  g.fillStyle = color("--rule");
  g.fillRect(8, h / 2 - .75, w - 16, 1.5);
  parse.steps.forEach((s, i) => {
    const kind = s.action[0];
    const tall = kind === "s" ? 13 : kind === "r" ? 8 : 15;
    g.globalAlpha = i < step ? 1 : .32;
    g.fillStyle = color({ s: "--shift", r: "--reduce", a: "--accept" }[kind] ?? "--reduce");
    // Shifts rise above the line, reductions hang below it.
    g.fillRect(xOf(i + 1) - Math.min(5, gap * .7) / 2, kind === "r" ? h / 2 + 2 : h / 2 - tall - 2, Math.max(1, Math.min(5, gap * .7)), tall);
  });
  g.globalAlpha = 1;
  g.fillStyle = color("--ink");
  g.fillRect(xOf(step) - 1, 2, 2, h - 4);
  g.beginPath();
  g.arc(xOf(step), h / 2, 6, 0, 7);
  g.fill();
}

function pause() {
  clearTimeout(timer);
  timer = 0;
  document.body.classList.remove("playing");
  $("play-label").textContent = "Play";
}

function play() {
  if (step === parse.steps.length) show(0);
  const wait = Math.max(110, Math.min(750, 16000 / parse.steps.length));
  document.body.classList.add("playing");
  $("play-label").textContent = "Pause";
  const tick = () => {
    show(step + 1);
    if (step < parse.steps.length) timer = setTimeout(tick, wait);
    else pause();
  };
  timer = setTimeout(tick, Math.min(300, wait));
}

const toggle = () => (timer ? pause() : play());
const go = (k) => { pause(); show(k); };
$("play").onclick = toggle;
$("back").onclick = () => go(step - 1);
$("next").onclick = () => go(step + 1);
$("seek").oninput = (e) => go(Number(e.target.value));
addEventListener("keydown", (e) => {
  if (e.ctrlKey || e.metaKey || e.altKey || e.target.closest("input, textarea, [role=radiogroup], #scroll, #code")) return;
  const move = { ArrowRight: step + 1, ArrowLeft: step - 1, Home: 0, End: parse.steps.length }[e.key];
  if (move !== undefined) { e.preventDefault(); go(move); }
  else if (e.key === " " && !e.target.closest("button")) { e.preventDefault(); toggle(); }
});

// ── Choosing and editing ────────────────────────────────────────────────────

function choose(next, focus) {
  language = next;
  table = null;
  [...$("languages").children].forEach((b, i) => {
    const on = languages[i] === language;
    b.setAttribute("aria-checked", on);
    b.tabIndex = on ? 0 : -1;
    if (on && focus) b.focus();
    if (on) b.scrollIntoView({ block: "nearest", inline: "nearest" });
  });
  $("input").value = language.input;
  $("grammar").value = language.grammar;
  loadGrammar();
}

$("languages").append(...languages.map((l) => {
  const button = el("button", { type: "button", textContent: l.name, onclick: () => choose(l) });
  button.setAttribute("role", "radio");
  return button;
}));
$("languages").addEventListener("keydown", (e) => {
  const by = { ArrowRight: 1, ArrowDown: 1, ArrowLeft: -1, ArrowUp: -1 }[e.key];
  if (!by) return;
  e.preventDefault();
  choose(languages[(languages.indexOf(language) + by + languages.length) % languages.length], true);
});

function setEditing(on) {
  $("grammar").hidden = $("grammar-help").hidden = !on;
  $("rules").hidden = on;
  $("edit").textContent = on ? "Done" : "Edit";
  $("edit").setAttribute("aria-pressed", on);
}
$("edit").onclick = () => {
  const on = $("grammar").hidden;
  setEditing(on);
  if (on) $("grammar").focus();
};
let typing;
$("grammar").oninput = () => {
  clearTimeout(typing);
  typing = setTimeout(() => { language.grammar = $("grammar").value; loadGrammar(); }, 220);
};
$("restore").onclick = () => {
  language.grammar = $("grammar").value = language.original;
  loadGrammar();
  $("edit").focus();
};
$("input").oninput = () => { language.input = $("input").value; loadInput(); };
$("input").onkeydown = (e) => { if (e.key === "Enter") { e.preventDefault(); loadInput("start"); play(); } };

let width = 0;
new ResizeObserver(() => {
  const size = $("stage").clientWidth * 1e4 + $("stage").clientHeight;
  if (!parse || size === width) return;
  width = size;
  layoutTree();
  drawTree();
  drawTicks();
  drawMarks();
}).observe($("stage"));

await document.fonts.ready;
choose(language);
if (!calm.matches) { show(0); play(); }
