// Checks the WebAssembly engine under Node: `make -C web test`.

const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");

const createShayveri = require("./shayveri.js");
const root = path.join(__dirname, "..");
globalThis.self = globalThis;
require("./net.js");

(async () => {
  const lines = [];
  const engine = await createShayveri({ print: (line) => lines.push(line) });
  const call = (name, types = [], args = []) => engine.ccall(name, "string", types, args);
  const state = (moves) => JSON.parse(call("sv_state", ["string"], [moves]));
  const go = (moves, ms, book) =>
    JSON.parse(call("sv_go", ["string", "number", "number"], [moves, ms, book ? 1 : 0]));

  const net = fs.readFileSync(path.join(root, self.SHAYVERI.net));
  assert.equal(net.length, self.SHAYVERI.netBytes, "net.js has the wrong network size");
  engine.FS.writeFile("/net", net);
  assert.equal(call("sv_init", ["string"], ["/net"]), "");

  // Same tree as the native engine.
  const expected = Number(
    /BENCH_SIGNATURE_NODES = (\d+)/.exec(fs.readFileSync(path.join(root, "debug/uci_check.py"), "utf8"))[1],
  );
  let start = performance.now();
  const nodes = engine.ccall("sv_bench", "number", [], []);
  const benchMs = performance.now() - start;
  assert.equal(nodes, expected, "bench signature differs from the native engine");
  console.log(`bench ${nodes} nodes, ${Math.round(nodes / benchMs)} knps`);

  // Rules and notation.
  assert.equal(state("").legal.length, 20);
  assert.deepEqual(state("e2e4 e7e5 g1f3 b8c6 f1c4 g8f6 e1g1").san, ["e4", "e5", "Nf3", "Nc6", "Bc4", "Nf6", "O-O"]);
  assert.deepEqual(state("e2e4 a7a6 e4e5 d7d5 e5d6").san.at(-1), "exd6");
  assert.equal(state("d2d4 d7d5 g1f3 g8f6 b1d2").san.at(-1), "Nbd2");
  const mate = state("f2f3 e7e5 g2g4 d8h4");
  assert.equal(mate.status, "checkmate");
  assert.equal(mate.san.at(-1), "Qh4#");
  assert.equal(state("g1f3 g8f6 f3g1 f6g8 g1f3 g8f6 f3g1 f6g8").status, "repetition");
  assert.equal(state("e2e4 e7e4").san.length, 1, "an illegal move must end the replay");
  const promotion = state("a2a4 b7b5 a4b5 a7a6 b5a6 c8b7 a6b7 b8c6 b7a8q");
  assert.equal(promotion.san.at(-1), "bxa8=Q");

  // Book, search and time control.
  assert.equal(go("", 100, true).book, true);
  lines.length = 0;
  const found = go("e2e4 e7e5 d1h5 b8c6 f1c4 g8f6", 300, false);
  assert.equal(found.move, "h5f7", "missed mate in one");
  assert.match(lines.at(-1), /score mate 1 .* pv h5f7/);
  for (const ms of [200, 1000, 3000]) {
    engine.ccall("sv_new_game", null, [], []);
    start = performance.now();
    const result = go("d2d4 g8f6 c2c4 e7e6 b1c3 f8b4 e2e3 e8g8 f1d3 d7d5", ms, false);
    const spent = performance.now() - start;
    assert.ok(spent < ms * 1.25 + 50, `asked for ${ms} ms, took ${spent}`);
    console.log(`${ms} ms: ${lines.at(-1).slice(0, 110)} (${Math.round(spent)} ms used)`);
  }

  // Network view.
  const trace = JSON.parse(call("sv_trace", ["string"], [""]));
  assert.equal(Object.keys(trace.pieces).length, 30);
  assert.ok(trace.pieces.d1 > 300 && trace.pieces.d8 < -300, "queens should matter");
  assert.ok(trace.control[20] > 0 && trace.control[44] < 0, "each side should control its own third rank");
  // The page shows the evaluation as a sum of neurons, so the sum has to match,
  // and each neuron has to follow from its own inputs. Both sides to move.
  const PIECES = "PNBRQKpnbrqk";
  for (const moves of ["", "e2e4", "e2e4 c7c5 g1f3 d7d6 d2d4 c5d4 f3d4 g8f6", "e2e4 e7e5 e1e2 e8e7 e2d3"]) {
    const { eval: total, constant } = JSON.parse(call("sv_trace", ["string"], [moves]));
    const first = engine.ccall("sv_pushes", "number", ["string"], [moves]) / 4;
    const pushes = engine.HEAPF32.slice(first, first + 1024);
    const sum = pushes.reduce((a, b) => a + b, constant);
    assert.ok(Math.abs(sum - total) < 1.01, `neurons add up to ${sum}, not ${total}`);

    const rows = state(moves).fen.split(" ")[0].split("/");
    for (const index of [3, 511, 512, 900]) {
      const neuron = JSON.parse(call("sv_neuron", ["string", "number"], [moves, index]));
      let value = neuron.start;
      rows.forEach((row, i) => {
        let file = 0;
        for (const c of row) {
          if (c >= "1" && c <= "8") file += Number(c);
          else value += neuron.inputs[PIECES.indexOf(c) * 64 + (7 - i) * 8 + file++];
        }
      });
      assert.equal(value, neuron.total, `inputs of neuron ${index} don't add up after "${moves}"`);
      assert.ok(Math.abs(neuron.push - pushes[index]) < 0.01);
    }
    console.log(`${moves || "start"}: ${sum.toFixed(2)} = ${total}`);
  }
  console.log(`memory: ${engine.HEAPU8.length / 1048576} MB`);
  console.log("all web engine checks passed");
})().catch((error) => {
  console.error(error);
  process.exit(1);
});
