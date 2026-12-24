"use strict";

const $ = (id) => document.getElementById(id);
const FILES = "abcdefgh";
const NAMES = { p: "pawn", n: "knight", b: "bishop", r: "rook", q: "queen", k: "king" };
const START_FEN = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
const SVG = "http://www.w3.org/2000/svg";
const count = new Intl.NumberFormat("en");
const calm = matchMedia("(prefers-reduced-motion: reduce)");

const isWhite = (piece) => piece === piece.toUpperCase();
const describe = (piece) => `${isWhite(piece) ? "White" : "Black"}’s ${NAMES[piece.toLowerCase()]}`;
const squareOf = (file, rank) => FILES[file] + (rank + 1);
const signed = (value, digits) => {
  const text = Math.abs(value).toFixed(digits);
  return Number(text) === 0 ? text : (value < 0 ? "−" : "+") + text;
};

function pieceSvg(piece) {
  const svg = document.createElementNS(SVG, "svg");
  svg.setAttribute("class", isWhite(piece) ? "white" : "black");
  svg.setAttribute("aria-hidden", "true");
  const use = document.createElementNS(SVG, "use");
  use.setAttribute("href", `#piece-${piece.toLowerCase()}`);
  svg.append(use);
  return svg;
}

// { e1: "K", ... }
function readFen(fen) {
  const placed = {};
  fen.split(" ")[0].split("/").forEach((row, i) => {
    let file = 0;
    for (const c of row) {
      if (c >= "1" && c <= "8") file += Number(c);
      else placed[squareOf(file++, 7 - i)] = c;
    }
  });
  return placed;
}

// The engine, behind promises. Its worker can't be interrupted, so stopping a
// search means replacing the worker; the browser cache still has the network.

const engine = {
  worker: null,
  loading: null,
  part: 1, // Of the network, while it downloads
  waiting: new Map(),
  nextId: 1,
  onProgress: () => {},
  onInfo: () => {},

  load() {
    if (this.loading) return this.loading;
    this.worker = new Worker("web/worker.js");
    this.worker.onmessage = ({ data }) => {
      if (data.event === "progress") return this.onProgress(data.part);
      if (data.event === "info") return this.onInfo(data);
      const request = this.waiting.get(data.id);
      this.waiting.delete(data.id);
      if (data.error) request.reject(new Error(data.error));
      else request.resolve(data.result);
    };
    this.worker.onerror = (event) => {
      event.preventDefault();
      this.stop(new Error(event.message || "Check your connection and try again."));
    };
    this.onProgress(0);
    this.loading = this.ask("load");
    return this.loading;
  },

  ask(type, data = {}) {
    return new Promise((resolve, reject) => {
      const id = this.nextId++;
      this.waiting.set(id, { resolve, reject });
      this.worker.postMessage({ id, type, ...data });
    });
  },

  stop(reason) {
    if (this.worker) this.worker.terminate();
    this.worker = null;
    this.loading = null;
    this.part = 1;
    const waiting = [...this.waiting.values()];
    this.waiting.clear();
    for (const request of waiting) request.reject(reason);
  },
};

// Board

const board = {
  root: $("board"),
  squares: {},
  pieces: [], // { square, piece, node }
  flipped: false,
  picked: null,
  legal: [],
  onMove: () => {},
  onIdlePress: () => {},

  build() {
    for (let i = 0; i < 64; ++i) {
      const node = document.createElement("button");
      node.type = "button";
      node.tabIndex = -1;
      this.root.append(node);
    }
    this.layer = document.createElement("div");
    this.layer.className = "pieces";
    this.arrows = document.createElementNS(SVG, "svg");
    this.arrows.setAttribute("class", "arrows");
    this.arrows.setAttribute("viewBox", "0 0 8 8");
    this.root.append(this.layer, this.arrows);
    this.orient(false);

    this.root.addEventListener("pointerdown", (event) => this.press(event));
    this.root.addEventListener("click", (event) => {
      // Mouse and touch are handled by press(); this is Enter or Space.
      const node = event.target.closest(".square");
      if (node && event.detail === 0) this.choose(node.dataset.square);
    });
    this.root.addEventListener("keydown", (event) => this.steer(event));
  },

  orient(flipped) {
    this.flipped = flipped;
    this.squares = {};
    this.root.querySelectorAll(":scope > button").forEach((node, i) => {
      const x = i % 8;
      const y = i >> 3;
      const square = squareOf(flipped ? 7 - x : x, flipped ? y : 7 - y);
      node.className = `square${(x + y) % 2 ? " dark" : ""}`;
      node.dataset.square = square;
      node.innerHTML =
        (x === 0 ? `<i class="number">${square[1]}</i>` : "") + (y === 7 ? `<i class="file">${square[0]}</i>` : "");
      this.squares[square] = node;
    });
    this.squares[flipped ? "e7" : "e2"].tabIndex = 0;
    // Turning the board isn't a move, so nothing slides.
    this.layer.classList.add("still");
    for (const item of this.pieces) this.place(item);
    this.layer.getBoundingClientRect();
    this.layer.classList.remove("still");
  },

  // Column and row on screen.
  spot(square) {
    const file = FILES.indexOf(square[0]);
    const rank = Number(square[1]) - 1;
    return this.flipped ? [7 - file, rank] : [file, 7 - rank];
  },

  place(item) {
    const [x, y] = this.spot(item.square);
    item.node.style.transform = `translate(${x * 100}%, ${y * 100}%)`;
  },

  // Moves the existing pieces to match, so that a move, castling, and a
  // takeback all slide instead of jumping.
  show(fen, { last = "", check = false, legal = [] } = {}) {
    const placed = readFen(fen);
    const moving = [];
    const kept = [];
    for (const item of this.pieces) {
      if (placed[item.square] === item.piece) {
        delete placed[item.square];
        kept.push(item);
      } else {
        moving.push(item);
      }
    }
    for (const [square, piece] of Object.entries(placed)) {
      let i = moving.findIndex((item) => item.piece === piece && last.startsWith(item.square));
      if (i < 0) i = moving.findIndex((item) => item.piece === piece);
      let item;
      if (i >= 0) {
        [item] = moving.splice(i, 1);
        item.square = square;
      } else {
        const node = document.createElement("div");
        node.className = "piece";
        node.append(pieceSvg(piece));
        item = { square, piece, node };
        this.layer.append(node);
      }
      this.place(item);
      kept.push(item);
    }
    for (const item of moving) item.node.remove();
    this.pieces = kept;

    this.legal = legal;
    this.pick(null);
    const turn = fen.split(" ")[1];
    const full = readFen(fen);
    for (const [square, node] of Object.entries(this.squares)) {
      const piece = full[square];
      node.classList.toggle("last", last !== "" && (last.startsWith(square) || last.slice(2, 4) === square));
      node.classList.toggle("check", check && piece === (turn === "w" ? "K" : "k"));
      node.classList.toggle("movable", legal.some((move) => move.startsWith(square)));
      node.setAttribute("aria-label", piece ? `${square}, ${describe(piece)}` : square);
    }
  },

  pick(square) {
    this.picked = square;
    this.root.querySelector(".promotion")?.remove();
    for (const [name, node] of Object.entries(this.squares)) {
      const target = square !== null && this.legal.some((move) => move.startsWith(square + name));
      node.classList.toggle("picked", name === square);
      node.classList.toggle("target", target);
      node.classList.toggle("taken", target && this.pieces.some((item) => item.square === name));
    }
  },

  // A square was clicked, dropped on, or entered with the keyboard.
  choose(square) {
    const moves = this.picked ? this.legal.filter((move) => move.startsWith(this.picked + square)) : [];
    if (moves.length === 1) return this.onMove(moves[0]);
    if (moves.length > 1) return this.promote(square, moves);
    const own = this.legal.some((move) => move.startsWith(square));
    this.pick(own && square !== this.picked ? square : null);
  },

  promote(square, moves) {
    const [x, y] = this.spot(square);
    const white = square[1] === "8";
    const menu = document.createElement("div");
    menu.className = `promotion${y === 7 ? " up" : ""}`;
    menu.style.left = `${x * 12.5}%`;
    menu.style[y === 7 ? "bottom" : "top"] = "0";
    for (const kind of "qnrb") {
      const button = document.createElement("button");
      button.type = "button";
      button.setAttribute("aria-label", `Promote to ${NAMES[kind]}`);
      button.append(pieceSvg(white ? kind.toUpperCase() : kind));
      button.onclick = (event) => {
        event.stopPropagation();
        this.onMove(moves.find((move) => move.endsWith(kind)));
      };
      menu.append(button);
    }
    this.root.append(menu);
    menu.firstChild.focus();
  },

  squareAt(event) {
    const box = this.root.getBoundingClientRect();
    const x = Math.floor(((event.clientX - box.left) / box.width) * 8);
    const y = Math.floor(((event.clientY - box.top) / box.height) * 8);
    if (x < 0 || x > 7 || y < 0 || y > 7) return null;
    return this.flipped ? squareOf(7 - x, y) : squareOf(x, 7 - y);
  },

  press(event) {
    if (event.button !== 0 || event.target.closest(".promotion")) return;
    const square = this.squareAt(event);
    if (!square) return;
    if (this.legal.length === 0) return this.onIdlePress();
    const wasPicked = this.picked === square;
    if (!this.legal.some((move) => move.startsWith(square))) return this.choose(square);
    this.pick(square);

    const item = this.pieces.find((candidate) => candidate.square === square);
    const start = [event.clientX, event.clientY];
    let held = false;
    let over = null;
    const move = (e) => {
      if (!held && Math.hypot(e.clientX - start[0], e.clientY - start[1]) < 5) return;
      held = true;
      const box = this.root.getBoundingClientRect();
      const size = box.width / 8;
      item.node.classList.add("held");
      item.node.style.transform =
        `translate(${e.clientX - box.left - size / 2}px, ${e.clientY - box.top - size / 2}px)`;
      const under = this.squareAt(e);
      if (under !== over) {
        this.squares[over]?.classList.remove("over");
        over = under;
        if (this.squares[over]?.classList.contains("target")) this.squares[over].classList.add("over");
      }
    };
    const end = (e) => {
      window.removeEventListener("pointermove", move);
      window.removeEventListener("pointerup", end);
      window.removeEventListener("pointercancel", end);
      this.squares[over]?.classList.remove("over");
      if (!held) {
        if (wasPicked) this.pick(null);
        return;
      }
      const target = e.type === "pointerup" ? this.squareAt(e) : null;
      const legal = this.picked === square && this.legal.some((m) => m.startsWith(square + target));
      if (legal) this.choose(target);
      this.place(item);
      // Dropped by hand, so it's already there: don't slide it again.
      requestAnimationFrame(() => item.node.classList.remove("held"));
    };
    window.addEventListener("pointermove", move);
    window.addEventListener("pointerup", end);
    window.addEventListener("pointercancel", end);
  },

  steer(event) {
    if (event.key === "Escape") return this.pick(null);
    const step = { ArrowLeft: [-1, 0], ArrowRight: [1, 0], ArrowUp: [0, -1], ArrowDown: [0, 1] }[event.key];
    const node = event.target.closest(".square");
    if (!step || !node) return;
    event.preventDefault();
    const [x, y] = this.spot(node.dataset.square);
    const nx = Math.min(7, Math.max(0, x + step[0]));
    const ny = Math.min(7, Math.max(0, y + step[1]));
    const next = this.squares[this.flipped ? squareOf(7 - nx, ny) : squareOf(nx, 7 - ny)];
    node.tabIndex = -1;
    next.tabIndex = 0;
    next.focus();
  },

  // Piece values, in pawns, and the number of extra attackers on each square.
  // Either can be null.
  overlay(values, control) {
    for (const item of this.pieces) {
      const value = values?.[item.square];
      item.node.querySelector("b")?.remove();
      item.node.firstChild.style.scale = value ? value.size : "";
      if (!value) continue;
      const label = document.createElement("b");
      label.textContent = value.pawns < 0 ? `−${Math.abs(value.pawns).toFixed(1)}` : value.pawns.toFixed(1);
      item.node.append(label);
    }
    for (const [square, node] of Object.entries(this.squares)) {
      const extra = control ? control[(Number(square[1]) - 1) * 8 + FILES.indexOf(square[0])] : 0;
      const depth = Math.min(0.85, 0.2 + Math.abs(extra) * 0.2);
      if (extra === 0) node.style.removeProperty("--control");
      else node.style.setProperty("--control", extra > 0 ? `rgba(224, 185, 63, ${depth})` : `rgba(6, 60, 43, ${depth})`);
    }
  },

  // Arrows for a planned move and the reply to it.
  point(moves) {
    this.arrows.replaceChildren(
      ...moves.map((move, i) => {
        const [x1, y1] = this.spot(move.slice(0, 2)).map((v) => v + 0.5);
        const [x2, y2] = this.spot(move.slice(2, 4)).map((v) => v + 0.5);
        const length = Math.hypot(x2 - x1, y2 - y1);
        const path = document.createElementNS(SVG, "path");
        path.setAttribute("d", `M.3-.08H${length - 0.42}V-.24L${length - 0.06} 0 ${length - 0.42} .24V.08H.3Z`);
        path.setAttribute(
          "transform",
          `translate(${x1} ${y1}) rotate(${(Math.atan2(y2 - y1, x2 - x1) * 180) / Math.PI})`,
        );
        if (i > 0) path.setAttribute("class", "answer");
        return path;
      }),
    );
  },
};

// Game. The person plays the side at the bottom and the engine the one on top.

const OPENING_MOVES = [...FILES]
  .flatMap((file) => [`${file}2${file}3`, `${file}2${file}4`])
  .concat("b1a3", "b1c3", "g1f3", "g1h3");

const START = {
  position: { fen: START_FEN, turn: "w", check: false, status: "playing", legal: OPENING_MOVES, san: [] },
  view: { ...SHAYVERI.start, pushes: Float32Array.from(SHAYVERI.start.pushes) },
};

const game = {
  moves: [],
  records: [START], // After each move: { position, view, score }
  shown: null, // Which record is on the board, or null for the latest
  solo: false, // The engine plays both sides
  search: "", // "move" or "hint" while the engine is searching
  arrows: [],
  turn: 0, // Goes up with every change, so late answers can be recognised

  get human() {
    return this.solo ? null : board.flipped ? "b" : "w";
  },
  get last() {
    return this.records.at(-1);
  },
};

// The network is trained so that this gives the expected result, from 0 to 1.
const chances = (score) => 1 / (1 + Math.exp(-score / 400));

const RESULTS = { checkmate: "checkmate", stalemate: "stalemate", material: "insufficient material", fifty: "the fifty-move rule", repetition: "repetition" };

// White's share of the bar in percent, and the text on it.
function verdict({ position, view, score }) {
  if (position?.status === "checkmate") return position.turn === "w" ? [0, "0–1"] : [100, "1–0"];
  if (position && position.status !== "playing") return [50, "½–½"];
  if (score?.mate) return score.value > 0 ? [100, `M${score.value}`] : [0, `−M${-score.value}`];
  const value = score?.value ?? view?.eval;
  if (value === undefined) return null;
  return [Math.min(97, Math.max(3, 100 * chances(value))), signed(value / 100, 1)];
}

function drawBalance(record) {
  const found = verdict(record);
  if (!found) return;
  const [white, text] = found;
  const bar = $("balance");
  bar.style.setProperty("--share", `${white}%`);
  bar.classList.toggle("flipped", board.flipped);
  bar.classList.toggle("light", white >= 50);
  bar.classList.toggle("low", white >= 50 !== board.flipped);
  bar.setAttribute("aria-label", `Evaluation for White: ${text}`);
  $("balance-text").textContent = text;
}

function drawGraph(ply) {
  const values = game.records.map((record) => verdict(record)?.[0]);
  for (let i = 0; i < values.length; ++i) values[i] ??= values[i - 1] ?? 50;
  const last = Math.max(1, values.length - 1);
  const points = values.map((white, i) => `${(i / last) * 100} ${100 - white}`);
  const x = (ply / last) * 100;
  const line = (name, d) => `<path class="${name}" vector-effect="non-scaling-stroke" d="${d}"/>`;
  $("graph").setAttribute("viewBox", "0 0 100 100");
  $("graph").setAttribute("preserveAspectRatio", "none");
  $("graph").innerHTML =
    (values.length > 1 ? `<path class="area" d="M0 100L${points.join("L")}L100 100Z"/>` : "") +
    line("middle", "M0 50H100") +
    (values.length > 1 ? line("now", `M${x} 0V100`) : "");
}

function drawMoves(ply) {
  const { san } = game.last.position ?? game.records.at(-2).position;
  $("moves").replaceChildren(
    ...Array.from({ length: Math.ceil(san.length / 2) }, (_, i) => {
      const item = document.createElement("li");
      item.append(`${i + 1}.`);
      san.slice(i * 2, i * 2 + 2).forEach((text, j) => {
        const button = document.createElement("button");
        button.type = "button";
        button.textContent = text;
        if (i * 2 + j + 1 === ply) button.setAttribute("aria-current", "true");
        button.onclick = () => lookAt(i * 2 + j + 1);
        item.append(button);
      });
      return item;
    }),
  );
  const current = $("moves").querySelector("[aria-current]");
  if (current) {
    const list = $("moves");
    const top = current.offsetTop - list.offsetTop;
    if (top < list.scrollTop || top > list.scrollTop + list.clientHeight - 30) list.scrollTop = top - 30;
  } else {
    $("moves").scrollTop = 0;
  }
}

// The names and what each side is doing.
function drawPlayers(record) {
  const bottom = board.flipped ? "b" : "w";
  const { status, turn } = game.last.position ?? { status: "playing", turn: "" };
  const states = { w: "", b: "" };
  if (status === "checkmate") states[turn === "w" ? "b" : "w"] = "Wins by checkmate";
  else if (status !== "playing") states.w = states.b = `Draw by ${RESULTS[status]}`;
  else if (engine.part < 1) states[game.solo ? turn : bottom === "w" ? "b" : "w"] = `Loading ${Math.round(engine.part * 100)}%`;
  else if (game.search === "hint") states[bottom] = "Finding a hint";
  else if (game.search === "move") states[turn] = "Thinking";
  else if (turn && turn === game.human) states[turn] = record !== game.last ? "Tap the board to return" : game.last.position.check ? "Check" : "Your move";

  if (record.book && record.position) states[record.position.turn === "w" ? "b" : "w"] ||= "Book move";

  $("bottom-name").textContent = game.solo ? "SHAYVERI" : "You";
  for (const [place, side] of [["bottom", bottom], ["top", bottom === "w" ? "b" : "w"]]) {
    const state = $(`${place}-state`);
    state.textContent = states[side];
    state.parentElement.classList.toggle("moving", status === "playing" && turn === side);
    state.parentElement.querySelector(".swatch").classList.toggle("dark", side === "b");
  }
}

// Average value of a starting pawn, and of each kind of piece in pawns.
const NORMAL = (() => {
  const placed = readFen(START_FEN);
  const all = {};
  for (const [square, value] of Object.entries(START.view.pieces)) (all[placed[square].toLowerCase()] ??= []).push(Math.abs(value));
  return Object.fromEntries(Object.entries(all).map(([kind, list]) => [kind, list.reduce((a, b) => a + b) / list.length]));
})();

function pieceValues({ position, view }) {
  const values = {};
  const placed = readFen(position.fen);
  for (const [square, change] of Object.entries(view.pieces)) {
    const piece = placed[square];
    const value = isWhite(piece) ? change : -change;
    // Area shows the value against a normal piece of that kind.
    const size = Math.min(1.35, Math.max(0.5, Math.sqrt(Math.max(0, value / NORMAL[piece.toLowerCase()]))));
    values[square] = { pawns: value / NORMAL.p, size };
  }
  return values;
}

// Things drawn on or beside the board that can be switched off.
const show = { arrows: true, evaluation: true, values: false, control: false };

function drawOverlays(record) {
  document.body.classList.toggle("no-evaluation", !show.evaluation);
  const ready = record.position && record.view;
  board.overlay(show.values && ready ? pieceValues(record) : null, show.control && ready ? record.view.control : null);
  const live = record === game.last;
  board.point(live && (show.arrows || game.search === "") ? game.arrows : []);
}

function draw() {
  const ply = game.shown ?? game.moves.length;
  const record = game.records[ply];
  const live = record === game.last;
  const { position } = record;
  if (position) {
    const mine = live && position.status === "playing" && position.turn === game.human && game.search !== "move";
    board.show(position.fen, {
      last: game.moves[ply - 1],
      check: position.check,
      legal: mine ? position.legal : [],
    });
    $("hint").disabled = !mine || game.search === "hint";
    if (record.view) network.show(record, ply);
  }
  if (!(live && game.search === "move" && !record.score)) drawBalance(record);
  drawGraph(ply);
  drawMoves(ply);
  drawPlayers(record);
  drawOverlays(record);

  $("undo").disabled = game.moves.length === 0 || game.solo;
  $("reset").disabled = game.moves.length === 0;
  $("copy").disabled = game.moves.length === 0;
  $("watch").textContent = game.solo ? "Stop" : "CPU v CPU";
  $("watch").classList.toggle("on", game.solo);
}

function lookAt(ply) {
  game.shown = ply === game.moves.length ? null : ply;
  draw();
}

const visible = () =>
  document.hidden
    ? new Promise((resolve) => document.addEventListener("visibilitychange", resolve, { once: true }))
    : Promise.resolve();
const pause = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
const pace = () => Number(document.querySelector("input[name=pace]:checked").value);

// Brings the page up to date with game.moves, then lets the engine move if
// it's the engine's turn.
async function play() {
  const turn = ++game.turn;
  const current = () => turn === game.turn;
  const ply = game.moves.length;
  const moves = game.moves.join(" ");
  $("alert").hidden = true;
  try {
    await engine.load();
    const position = await engine.ask("state", { moves });
    if (!current()) return;
    const record = (game.records[ply] ??= {});
    record.position = position;
    game.search = position.status === "playing" && position.turn !== game.human ? "move" : "";
    if (!record.view)
      engine
        .ask("network", { moves })
        .then((view) => {
          record.view = view;
          if (current()) draw();
        })
        .catch(() => {});
    draw();
    announce(position);
    if (!game.search) return;

    mind.stale = true;
    if (game.solo) await visible();
    const started = performance.now();
    const reply = await engine.ask("go", { moves, ms: pace() });
    // Book moves come back at once; leave time to see them.
    await pause(Math.max(0, 450 - (performance.now() - started)));
    if (!current()) return;
    if (reply.book) mind.book();
    game.search = "";
    game.arrows = [];
    game.moves.push(reply.move);
    game.records.push({ score: carry(record.score, position.turn), book: reply.book });
    if (!game.solo) game.shown = null;
    play();
  } catch (error) {
    if (current()) fail(error);
  }
}

// The score after the engine's own move: the same, but one move closer to a
// mate that it is giving.
function carry(score, mover) {
  if (!score?.mate) return score;
  const sign = mover === "w" ? 1 : -1;
  return Math.sign(score.value) === sign ? { mate: true, value: score.value - sign } : score;
}

function announce({ san, status, turn, check }) {
  const said = san.length ? `${san.at(-1)}. ` : "";
  $("spoken").textContent =
    status === "checkmate"
      ? `${said}Checkmate, ${turn === "w" ? "Black" : "White"} wins.`
      : status !== "playing"
        ? `${said}Draw by ${RESULTS[status]}.`
        : `${said}${check ? "Check. " : ""}${turn === game.human ? "Your move." : ""}`;
}

function fail(error) {
  game.search = "";
  engine.stop(error);
  draw();
  $("alert-text").textContent = explain(error);
  $("alert").hidden = false;
}

function explain(error) {
  if (location.protocol === "file:") return "The engine needs a web server. It can’t run from a file on disk.";
  if (error instanceof WebAssembly.CompileError || /wasm|WebAssembly/i.test(error.message))
    return "This browser is too old for the engine. It needs Chrome 91, Firefox 89, Safari 16.4, or newer.";
  return `The engine didn’t load. ${error.message}`;
}

// Every change to the game goes through here. A running search is dropped.
function change(update) {
  ++game.turn;
  if (game.search) engine.stop(new Error("stopped"));
  game.search = "";
  game.shown = null;
  game.arrows = [];
  update();
  game.records.length = Math.min(game.records.length, game.moves.length + 1);
}

board.onMove = (move) => {
  change(() => {
    game.moves.push(move);
    game.records.push({});
    // Show the move at once; the engine confirms the position right after.
    const { fen } = game.records.at(-2).position;
    const placed = readFen(fen);
    placed[move.slice(2, 4)] = move[4] ? (move[3] === "8" ? move[4].toUpperCase() : move[4]) : placed[move.slice(0, 2)];
    delete placed[move.slice(0, 2)];
    const rows = [8, 7, 6, 5, 4, 3, 2, 1].map((rank) => [...FILES].map((file) => placed[file + rank] || "1").join(""));
    board.show(`${rows.join("/")} ${fen.split(" ")[1] === "w" ? "b" : "w"}`, { last: move });
  });
  draw();
  play();
};
board.onIdlePress = () => {
  if (game.shown !== null) lookAt(game.moves.length);
};

$("retry").onclick = play;
$("flip").onclick = () => {
  // Watching a game, this only turns the board. Otherwise the sides swap too.
  if (game.solo) {
    board.orient(!board.flipped);
    return draw();
  }
  change(() => board.orient(!board.flipped));
  draw();
  play();
};
$("watch").onclick = () => {
  change(() => {
    if (!game.solo && game.last.position?.status !== "playing") game.moves = [];
    game.solo = !game.solo;
  });
  draw();
  play();
};
$("reset").onclick = () => {
  change(() => {
    game.moves = [];
    game.solo = false;
  });
  mind.clear();
  draw();
  play();
  engine.load().then(() => engine.ask("newGame")).catch(() => {});
};
$("undo").onclick = () => {
  change(() => {
    // Back to the person's own last turn.
    const theirs = game.human === "w" ? 1 : 0;
    do game.moves.pop();
    while (game.moves.length > 0 && game.moves.length % 2 === theirs);
  });
  mind.clear();
  draw();
  play();
};
$("hint").onclick = async () => {
  const turn = ++game.turn;
  const current = () => turn === game.turn;
  game.shown = null;
  game.search = "hint";
  game.arrows = [];
  mind.stale = true;
  draw();
  try {
    await engine.load();
    const reply = await engine.ask("go", { moves: game.moves.join(" "), ms: pace() });
    if (!current()) return;
    if (reply.book) mind.book();
    game.search = "";
    game.arrows = [reply.move];
    draw();
  } catch (error) {
    if (current()) fail(error);
  }
};
$("copy").onclick = async () => {
  const { san, status, turn } = game.last.position ?? game.records.at(-2).position;
  const result = status === "playing" ? "*" : status === "checkmate" ? (turn === "w" ? "0-1" : "1-0") : "1/2-1/2";
  const name = `SHAYVERI ${SHAYVERI.version}`;
  const tags = {
    Event: "SHAYVERI in the browser",
    Date: new Date().toISOString().slice(0, 10).replaceAll("-", "."),
    White: game.human === "w" ? "You" : name,
    Black: game.human === "b" ? "You" : name,
    Result: result,
  };
  const text = san.map((move, i) => (i % 2 ? move : `${i / 2 + 1}. ${move}`)).join(" ");
  const pgn = `${Object.entries(tags).map(([key, value]) => `[${key} "${value}"]`).join("\n")}\n\n${text} ${result}\n`;
  let done = "Copied";
  try {
    await navigator.clipboard.writeText(pgn);
  } catch {
    done = "Copy blocked";
  }
  $("copy").textContent = done;
  await pause(1400);
  $("copy").textContent = "Copy PGN";
};
$("graph").onclick = (event) => {
  const box = $("graph").getBoundingClientRect();
  lookAt(Math.round(((event.clientX - box.left) / box.width) * (game.records.length - 1)));
};

try {
  const saved = JSON.parse(localStorage.getItem("shayveri-show"));
  for (const name of Object.keys(show)) show[name] = saved[name] ?? show[name];
} catch {}
for (const input of $("toggles").querySelectorAll("input")) {
  input.checked = show[input.value];
  input.onchange = () => {
    show[input.value] = input.checked;
    draw();
    try {
      localStorage.setItem("shayveri-show", JSON.stringify(show));
    } catch {}
  };
}

// What the search prints

const EXPECTED = 6; // Moves of the expected line to show

const mind = {
  steps: [], // Best move after each finished depth
  stale: false, // Still showing the last search, until the new one reports

  clear() {
    this.stale = false;
    this.steps = [];
    $("ladder").replaceChildren();
    $("line").textContent = "";
    for (const id of ["depth", "nodes", "speed"]) $(id).textContent = "–";
  },

  // A book move comes without a search.
  book() {
    this.clear();
    const block = document.createElement("span");
    block.textContent = "Opening book";
    $("ladder").append(block);
    $("line").textContent = "No search needed";
  },

  hear(info) {
    if (!game.search || !info.san.length) return;
    if (this.stale) this.clear();
    const record = game.last;
    record.score = { mate: info.mate, value: record.position.turn === "w" ? info.score : -info.score };
    $("depth").textContent = info.depth;
    $("nodes").textContent = count.format(info.nodes);
    $("speed").textContent = count.format(info.nps);
    this.steps[info.depth - 1] = info.san[0];
    this.drawLadder();

    const ply = game.moves.length;
    $("line").textContent = info.san
      .slice(0, EXPECTED)
      .map((san, i) => {
        const number = Math.floor((ply + i) / 2) + 1;
        return (ply + i) % 2 === 0 ? `${number}. ${san}` : i === 0 ? `${number}… ${san}` : san;
      })
      .join(" ");

    if (game.search === "move") game.arrows = info.pv.slice(0, 2);
    if (game.shown !== null) return;
    drawBalance(record);
    drawGraph(ply);
    board.point(show.arrows && game.search === "move" ? game.arrows : []);
  },

  // One block for each stretch of depths that agreed on a move.
  drawLadder() {
    const runs = [];
    this.steps.forEach((move, i) => {
      if (runs.at(-1)?.move === move) runs.at(-1).to = i + 1;
      else runs.push({ move, from: i + 1, to: i + 1 });
    });
    const ladder = $("ladder");
    ladder.replaceChildren(
      ...runs.map(({ move, from, to }) => {
        const block = document.createElement("span");
        const depths = document.createElement("small");
        block.style.flexGrow = to - from + 1;
        depths.textContent = from === to ? from : `${from}–${to}`;
        block.append(move, depths);
        return block;
      }),
    );
    // Every block is at least as wide as its move. If they don't all fit, the
    // shallowest go.
    while (ladder.scrollWidth > ladder.clientWidth && ladder.children.length > 1) ladder.firstChild.remove();
    ladder.setAttribute(
      "aria-label",
      `Best move at each depth: ${runs.map(({ move, from, to }) => `${move} at ${from === to ? from : `${from} to ${to}`}`).join(", ")}`,
    );
  },
};

engine.onInfo = (info) => mind.hear(info);
engine.onProgress = (part) => {
  engine.part = part;
  drawPlayers(game.records[game.shown ?? game.moves.length]);
};

// The network section, which follows the position on the board

const PIECES = "PNBRQKpnbrqk";

const network = {
  from: new Float32Array(1024),
  to: new Float32Array(1024),
  index: START.view.neuron.index,
  chosen: false, // Someone picked a neuron, so keep it from move to move
  record: null,
  moves: "",

  build() {
    for (const piece of PIECES) {
      const cell = document.createElement("div");
      const canvas = document.createElement("canvas");
      canvas.width = canvas.height = 192;
      canvas.setAttribute("role", "img");
      canvas.setAttribute("aria-label", `Input weights for ${isWhite(piece) ? "white" : "black"} ${NAMES[piece.toLowerCase()]}s`);
      cell.append(pieceSvg(piece), canvas);
      $("looks").append(cell);
    }
    [$("view-w"), $("view-b")].forEach((canvas, view) => {
      const at = (event) => {
        const box = canvas.getBoundingClientRect();
        const x = Math.min(31, Math.max(0, Math.floor(((event.clientX - box.left) / box.width) * 32)));
        const y = Math.min(15, Math.max(0, Math.floor(((event.clientY - box.top) / box.height) * 16)));
        return view * 512 + y * 32 + x;
      };
      canvas.onclick = (event) => this.choose(at(event));
      canvas.onkeydown = (event) => {
        const step = { ArrowLeft: -1, ArrowRight: 1, ArrowUp: -32, ArrowDown: 32 }[event.key];
        if (!step) return;
        event.preventDefault();
        const here = this.index >> 9 === view ? this.index % 512 : 0;
        this.choose(view * 512 + Math.min(511, Math.max(0, here + step)));
      };
      new ResizeObserver(() => this.paint(1)).observe(canvas);
    });
  },

  show(record, ply) {
    if (this.record === record) return;
    this.record = record;
    this.moves = game.moves.slice(0, ply).join(" ");
    const { view } = record;

    this.from = this.to;
    this.to = view.pushes;
    const add = (list) => list.reduce((a, b) => a + b, 0) / 100;
    const [white, black] = [add(this.to.subarray(0, 512)), add(this.to.subarray(512))];
    const on = this.to.reduce((total, push) => total + (push !== 0), 0);
    $("active").textContent = `${count.format(on)} are on in this position.`;
    $("sum-w").textContent = signed(white, 2);
    $("sum-b").textContent = signed(black, 2);
    $("sum-c").textContent = signed(view.constant / 100, 2);
    $("total").textContent = signed(view.eval / 100, 2);

    if (!this.chosen) this.index = this.to.reduce((best, push, i) => (Math.abs(push) > Math.abs(this.to[best]) ? i : best), 0);
    this.fade();
    this.open();
  },

  choose(index) {
    this.index = index;
    this.chosen = true;
    this.paint(1);
    this.open();
  },

  // Fetches the chosen neuron and shows its steps.
  async open() {
    const { index, moves, record } = this;
    const current = () => index === this.index && record === this.record;
    const side = index < 512 ? "White" : "Black";
    $("neuron-name").textContent = `neuron ${(index % 512) + 1} on ${side}’s side`;
    let neuron = START.view.neuron;
    if (moves !== "" || index !== neuron.index) {
      try {
        await engine.load();
        neuron = await engine.ask("neuron", { moves, index });
      } catch (error) {
        if (current() && error.message !== "stopped") $("neuron-name").textContent = `a neuron that didn’t load. ${error.message}`;
        return;
      }
      if (!current()) return;
    }
    const { position, view } = record;
    const placed = readFen(position.fen);
    const sums = { white: 0, black: 0 };
    for (const [square, piece] of Object.entries(placed))
      sums[isWhite(piece) ? "white" : "black"] +=
        neuron.inputs[PIECES.indexOf(piece) * 64 + (Number(square[1]) - 1) * 8 + FILES.indexOf(square[0])];

    for (const node of document.querySelectorAll(".steps .side")) node.textContent = side;
    $("neuron-start").textContent = signed(neuron.start, 0);
    $("neuron-white").textContent = signed(sums.white, 0);
    $("neuron-black").textContent = signed(sums.black, 0);
    $("neuron-total").textContent = signed(neuron.total, 0);
    $("neuron-output").textContent = neuron.output;
    // The network scores for the side to move; the page counts for White.
    $("neuron-weight").textContent = `× ${signed(position.turn === "w" ? neuron.weight : -neuron.weight, 0)}`;
    $("neuron-push").textContent = signed(neuron.push / 100, 2);
    this.drawInputs(side, index < 512 ? view.whiteBucket : view.blackBucket, placed);
    this.drawCurve(neuron);
    this.paintInputs(neuron.inputs, placed);
  },

  // The square of the total between 0 and 255, which a quadratic curve draws
  // exactly, with the chosen neuron on it.
  drawCurve({ total, output }) {
    const x = (value) => 8 + ((value + 100) / 455) * 304;
    const y = (value) => 182 - (value / 255) * 150;
    const at = x(Math.min(355, Math.max(-100, total)));
    const text = `${signed(total, 0)} becomes ${output}`;
    $("curve").innerHTML =
      `<path class="grid" d="M8 ${y(0)}H312M${x(0)} ${y(255)}V${y(0)}M${x(255)} ${y(255)}V${y(0)}"/>` +
      `<path class="path" d="M8 ${y(0)}H${x(0)}Q${x(127.5)} ${y(0)} ${x(255)} ${y(255)}H312"/>` +
      `<circle cx="${at}" cy="${y(output)}" r="7"/>` +
      `<text x="${x(0)}" y="204">0</text><text x="${x(255)}" y="204">255</text>` +
      `<text class="strong" x="8" y="20">${text}</text>`;
    $("curve").setAttribute("aria-label", `Zero below 0, rising as a square, and flat above 255. Here, ${text}.`);
  },

  paintInputs(inputs, placed) {
    const strongest = Math.max(40, ...inputs.map(Math.abs));
    [...$("looks").children].forEach((cell, p) => {
      const context = cell.lastChild.getContext("2d");
      const size = 24;
      context.fillStyle = "#3f7d5e";
      context.fillRect(0, 0, 192, 192);
      for (let i = 0; i < 64; ++i) {
        const x = (i % 8) * size;
        const y = (7 - (i >> 3)) * size;
        const weight = inputs[p * 64 + i];
        const depth = Math.sqrt(Math.abs(weight) / strongest);
        context.fillStyle = weight > 0 ? `rgba(255, 255, 255, ${depth})` : `rgba(10, 42, 32, ${depth})`;
        context.fillRect(x, y, size - 2, size - 2);
        if (placed[squareOf(i % 8, i >> 3)] !== PIECES[p]) continue;
        context.beginPath();
        context.arc(x + size / 2 - 1, y + size / 2 - 1, 7, 0, 7);
        context.fillStyle = "#e0b93f";
        context.fill();
        context.strokeStyle = "#0a2a20";
        context.lineWidth = 2;
        context.stroke();
      }
    });
  },

  // The board, with the bucket of one side's king: two ranks of a file and its
  // mirror image.
  drawInputs(side, bucket, placed) {
    let cells = "";
    for (let y = 0; y < 8; ++y) {
      for (let x = 0; x < 8; ++x) {
        const rank = side === "White" ? 7 - y : y;
        const lit = (rank >> 1) * 4 + Math.min(x, 7 - x) === bucket;
        cells += `<path fill="${lit ? "var(--gold)" : (x + y) % 2 ? "var(--square)" : "#56967a"}" d="M${x} ${y}h1v1h-1Z"/>`;
      }
    }
    for (const [square, piece] of Object.entries(placed))
      cells +=
        `<svg x="${FILES.indexOf(square[0])}" y="${8 - Number(square[1])}" width="1" height="1" class="${isWhite(piece) ? "white" : "black"}">` +
        `<use href="#piece-${piece.toLowerCase()}"/></svg>`;
    $("inputs").innerHTML = cells;
    $("inputs").setAttribute("aria-label", `The position on the board. ${side}’s king uses set ${bucket + 1} of 16.`);
  },

  fade() {
    cancelAnimationFrame(this.frame);
    if (calm.matches) return this.paint(1);
    const start = performance.now();
    const step = (now) => {
      const part = Math.min(1, Math.max(0, (now - start) / 400));
      this.paint(part);
      if (part < 1) this.frame = requestAnimationFrame(step);
    };
    this.frame = requestAnimationFrame(step);
  },

  // Each side's 512 neurons, 32 across and 16 down.
  paint(part) {
    [$("view-w"), $("view-b")].forEach((canvas, view) => {
      const width = Math.round(canvas.clientWidth * devicePixelRatio);
      const height = Math.round(canvas.clientHeight * devicePixelRatio);
      if (width === 0) return;
      if (canvas.width !== width || canvas.height !== height) {
        canvas.width = width;
        canvas.height = height;
      }
      const context = canvas.getContext("2d");
      context.clearRect(0, 0, width, height);
      const [w, h] = [width / 32, height / 16];
      const gap = Math.max(1, h * 0.14);
      for (let i = 0; i < 512; ++i) {
        const push = this.from[view * 512 + i] * (1 - part) + this.to[view * 512 + i] * part;
        const [x, y] = [(i % 32) * w, (i >> 5) * h];
        context.fillStyle = "#3f7d5e";
        context.fillRect(x, y, w - gap, h - gap);
        const depth = Math.abs(push) < 0.01 ? 0 : Math.min(1, 0.3 + Math.sqrt(Math.abs(push) / 60) * 0.7);
        context.fillStyle = push > 0 ? `rgba(255, 255, 255, ${depth})` : `rgba(6, 26, 20, ${depth})`;
        context.fillRect(x, y, w - gap, h - gap);
        if (view * 512 + i !== this.index) continue;
        context.strokeStyle = "#e0b93f";
        context.lineWidth = Math.max(2, gap * 1.6);
        context.strokeRect(x - gap / 2, y - gap / 2, w, h);
      }
    });
  },
};

// Ratings

function drawRatings() {
  const { pools, fourThreads } = JSON.parse($("ratings").textContent);
  const groups = pools
    .map((pool, i) => ({
      name: pool.name,
      style: `pool-${i}`,
      releases: pool.releases
        .filter(([, , rating]) => rating !== null)
        .map(([version, title, rating, error]) => ({ version, title, rating, error, pool: pool.name })),
    }))
    .filter((pool) => pool.releases.length > 0);

  $("ratings-table").tBodies[0].replaceChildren(
    ...groups.flatMap((group) =>
      group.releases.map((release) => {
        const row = document.createElement("tr");
        for (const text of [release.version, release.title, group.name, release.rating.toFixed(1), `±${release.error.toFixed(1)}`]) {
          const cell = document.createElement("td");
          cell.textContent = text;
          row.append(cell);
        }
        return row;
      }),
    ),
  );

  const newest = pools.at(-1).releases;
  if (newest.every(([, , rating]) => rating !== null)) {
    const signed = (value) => `${Math.round(Math.abs(value))} Elo ${value < 0 ? "weaker" : "stronger"}`;
    const [[oldName, , before], [newName, , after]] = newest;
    const four = fourThreads[newName] !== null ? `, and ${signed(fourThreads[newName] - fourThreads[oldName])} on four` : "";
    $("gain").textContent = `${newName} is ${signed(after - before)} than ${oldName} on one thread${four}.`;
    $("gain").hidden = false;
  }

  const chart = $("chart");
  const draw = () => {
    const width = chart.clientWidth;
    const height = chart.clientHeight;
    const narrow = width < 760;
    const all = groups.flatMap((group) => group.releases);
    const low = Math.floor((Math.min(...all.map((r) => r.rating - r.error)) - 20) / 200) * 200;
    const high = Math.ceil((Math.max(...all.map((r) => r.rating + r.error)) + 20) / 200) * 200;
    const left = 46;
    const step = (width - left - 8) / all.length;
    const y = (rating) => 28 + (height - 84) * (1 - (rating - low) / (high - low));

    let marks = "";
    for (let line = low; line <= high; line += 200)
      marks += `<path class="grid" d="M${left} ${y(line)}H${width}"/><text x="0" y="${y(line) + 5}">${line}</text>`;

    let index = 0.5;
    groups.forEach((group, g) => {
      if (g > 0) {
        const x = left + step * (index - 0.5);
        marks += `<path class="divide" d="M${x} 12V${height - 2}"/>`;
      }
      for (const release of group.releases) release.x = left + step * index++;
      const points = group.releases.map((r) => `${r.x} ${y(r.rating)}`).join("L");
      marks += `<g class="${group.style}"><path class="path" d="M${points}"/>`;
      group.releases.forEach((r, i) => {
        const id = all.indexOf(r);
        const label = !narrow || i === 0;
        marks +=
          `<path class="error" d="M${r.x - 6} ${y(r.rating - r.error)}h12M${r.x - 6} ${y(r.rating + r.error)}h12M${r.x} ${y(r.rating - r.error)}V${y(r.rating + r.error)}"/>` +
          `<circle class="hit" data-id="${id}" tabindex="0" role="img" aria-label="${r.version}, ${r.title}: ${r.rating} plus or minus ${r.error}" cx="${r.x}" cy="${y(r.rating)}" r="22"/>` +
          `<circle class="dot" cx="${r.x}" cy="${y(r.rating)}" r="3.5" pointer-events="none"/>` +
          (label ? `<text x="${r.x}" y="${height - 30}" text-anchor="middle">${r.version.replace(/\.0$/, "")}</text>` : "");
      });
      const first = group.releases[0];
      const last = group.releases.at(-1);
      marks += `<text x="${(first.x + last.x) / 2}" y="${height - 6}" text-anchor="middle">${group.name}</text></g>`;
    });
    const first = all[0];
    const last = all.at(-1);
    marks += `<text class="strong" x="${first.x + 14}" y="${y(first.rating) + 22}">${Math.round(first.rating)}</text>`;
    marks += `<text class="strong" x="${last.x - 14}" y="${y(last.rating) - 14}" text-anchor="end">${Math.round(last.rating)}</text>`;
    if (!narrow) {
      const nnue = all.find((r) => r.version === "v2.0.0");
      const top = y(nnue.rating - nnue.error) + 8;
      marks += `<path class="pointer" d="M${nnue.x} ${top + 32}V${top}M${nnue.x - 6} ${top + 7}L${nnue.x} ${top}L${nnue.x + 6} ${top + 7}"/>`;
      marks += `<text x="${nnue.x}" y="${top + 50}" text-anchor="middle">First neural network</text>`;
    }
    chart.innerHTML = `<svg viewBox="0 0 ${width} ${height}">${marks}</svg>`;

    const tip = document.createElement("div");
    tip.className = "tip";
    tip.hidden = true;
    chart.append(tip);
    const show = (event) => {
      const hit = event.target.closest(".hit");
      tip.hidden = !hit;
      if (!hit) return;
      const r = all[hit.dataset.id];
      tip.innerHTML = `<b>${r.rating.toFixed(1)} ± ${r.error.toFixed(1)}</b>${r.version}, ${r.title}`;
      tip.style.left = `${Math.min(width - 116, Math.max(116, r.x))}px`;
      tip.style.top = `${y(r.rating)}px`;
    };
    chart.onpointerover = show;
    chart.onfocusin = show;
    chart.onpointerleave = chart.onfocusout = () => (tip.hidden = true);
  };
  let drawn = 0;
  new ResizeObserver(() => {
    if (chart.clientWidth !== drawn) draw();
    drawn = chart.clientWidth;
  }).observe(chart);
}

function markDownload() {
  const platform = `${navigator.userAgentData?.platform ?? ""} ${navigator.userAgent}`;
  if (/android|iphone|ipad/i.test(platform)) return;
  const os = /win/i.test(platform) ? "windows" : /mac/i.test(platform) ? "mac" : /linux/i.test(platform) ? "linux" : "";
  document.querySelector(`#downloads [data-os="${os}"]`)?.classList.add("yours");
}

board.build();
network.build();
draw();
drawRatings();
markDownload();
