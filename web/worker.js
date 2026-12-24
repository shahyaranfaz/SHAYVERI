// Runs the engine off the page's main thread. A search blocks this worker until
// it finishes; the page stops one early by terminating the worker.
//
// Requests are { id, type, moves, ... } and get { id, result } or { id, error }.
// { event: ... } messages report download progress and search output.

importScripts("net.js", "shayveri.js");

let engine;
let searching = "";

const call = (name, ...args) =>
  engine.ccall(name, "string", args.map((arg) => (typeof arg === "string" ? "string" : "number")), args);
const callJson = (name, ...args) => JSON.parse(call(name, ...args));

async function download(url, total) {
  const response = await fetch(url);
  if (!response.ok) throw new Error(`The network download failed (${response.status}).`);
  const bytes = new Uint8Array(total);
  const reader = response.body.getReader();
  let done = 0;
  for (;;) {
    const { done: finished, value } = await reader.read();
    if (finished) break;
    if (done + value.length > total) throw new Error("The network file is larger than expected.");
    bytes.set(value, done);
    done += value.length;
    postMessage({ event: "progress", part: done / total });
  }
  if (done !== total) throw new Error("The network download was cut short.");
  return bytes;
}

// "info depth 12 ... score cp 34 ... nodes 1234 nps 5678 ... pv e2e4 e7e5"
function readInfo(line) {
  const words = line.split(" ");
  if (words[0] !== "info" || words[1] !== "depth") return;
  const after = (key) => words[words.indexOf(key) + 1];
  const pv = words.slice(words.indexOf("pv") + 1);
  const played = searching ? searching.split(" ").length : 0;
  const san = callJson("sv_state", `${searching} ${pv.join(" ")}`).san.slice(played);
  postMessage({
    event: "info",
    depth: Number(after("depth")),
    score: Number(after(words.includes("mate") ? "mate" : "cp")),
    mate: words.includes("mate"),
    nodes: Number(after("nodes")),
    nps: Number(after("nps")),
    pv,
    san,
  });
}

const handlers = {
  async load() {
    const [instance, net] = await Promise.all([
      createShayveri({ print: readInfo }),
      download(`../${SHAYVERI.net}`, SHAYVERI.netBytes),
    ]);
    engine = instance;
    engine.FS.writeFile("/net", net);
    const error = call("sv_init", "/net");
    engine.FS.unlink("/net");
    if (error) throw new Error(error);
  },
  newGame: () => engine.ccall("sv_new_game", null, [], []),
  state: ({ moves }) => callJson("sv_state", moves),
  go({ moves, ms }) {
    searching = moves;
    return callJson("sv_go", moves, ms, 1);
  },
  network({ moves }) {
    const start = engine.ccall("sv_pushes", "number", ["string"], [moves]) / 4;
    return { ...callJson("sv_trace", moves), pushes: engine.HEAPF32.slice(start, start + 1024) };
  },
  neuron: ({ moves, index }) => callJson("sv_neuron", moves, index),
};

onmessage = async ({ data }) => {
  try {
    postMessage({ id: data.id, result: await handlers[data.type](data) });
  } catch (error) {
    postMessage({ id: data.id, error: error.message || String(error) });
  }
};
