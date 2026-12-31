// node tools/report_inbox/test.mjs: the inbox's function, with a KV in memory.
import assert from "node:assert/strict";
import { onRequestPost, parse, MAX_BODY, SENDER_DAY, ALL_DAY } from "./functions/api/report.js";

const kv = () => {
  const m = new Map();
  return { m, get: async (k, t) => (m.has(k) ? (t === "json" ? JSON.parse(m.get(k).v) : m.get(k).v) : null), put: async (k, v, o) => void m.set(k, { v, o }) };
};
const file = (name, text) => `=== ${name} ${text.length}\n${text}`;
const crash = "SlippWii crash report, number 12 on this card\nVERDICT crash: exception 3 at c2000000\nline\n";
const good = "SLIPPWII-REPORT 1 K7Q4M 1.10.0-beta.3 auto\n" + file("crash-4.txt", crash) + file("reports.txt", "12 crash-4.txt crash: x\n");
const post = (env, body, ip = "192.0.2.1", headers = {}) =>
  onRequestPost({ env, waitUntil() {}, request: new Request("https://x.test/api/report", { method: "POST", body, headers: { "CF-Connecting-IP": ip, ...headers } }) });
const fresh = () => ({ REPORTS: kv(), HASH_KEY: "test" });

let env = fresh();
assert.equal((await post(env, good)).status, 200);
const kept = [...env.REPORTS.m].filter(([k]) => k.startsWith("r/"));
assert.equal(kept.length, 1);
assert.equal(new TextDecoder().decode(kept[0][1].v), good);
assert.equal(kept[0][1].o.expirationTtl, 60 * 86400);
assert.deepEqual(kept[0][1].o.metadata, { code: "K7Q4M", version: "1.10.0-beta.3", how: "auto", verdict: "crash: exception 3 at c2000000", bytes: good.length });
assert(![...env.REPORTS.m].some(([k, { v }]) => (k + v).includes("192.0.2.1")), "an address is kept");

const bad = {
  empty: "", junk: "hello", html: "<html>", head: "SLIPPWII-REPORT 1 K7Q4M 1.10.0 auto\n",
  code: good.replace("K7Q4M", "K7Q4O"), name: good.replace("crash-4.txt", "../../x.txt"), size: good.replace(/crash-4.txt \d+/, "crash-4.txt 9999"),
  not: "SLIPPWII-REPORT 1 K7Q4M 1.10.0 auto\n" + file("crash-1.txt", "buy things"), tail: good + "more", nul: good + "\0", utf8: good.replace("line", "l\u00efne"),
};
for (const [name, body] of Object.entries(bad)) assert.equal((await post(env, body, "192.0.2.9")).status, 400, name);
assert.equal([...env.REPORTS.m].filter(([k]) => k.startsWith("r/")).length, 1);

// too big, said or not
assert.equal((await post(env, "x".repeat(MAX_BODY + 1), "192.0.2.3")).status, 413);
const chunks = new ReadableStream({ pull(c) { c.enqueue(new Uint8Array(65536).fill(65)); } });
const long = new Request("https://x.test/", { method: "POST", body: chunks, duplex: "half", headers: { "CF-Connecting-IP": "192.0.2.4" } });
assert.equal((await onRequestPost({ env, request: long, waitUntil() {} })).status, 413);

// a sender's day, everyone's day, the switch
env = fresh();
for (let i = 0; i < SENDER_DAY; i++) assert.equal((await post(env, good)).status, 200);
assert.equal((await post(env, good)).status, 429);
assert.equal((await post(env, good, "192.0.2.2")).status, 200);
env.REPORTS.m.set(`n/${new Date().toISOString().slice(0, 10)}/all`, { v: JSON.stringify({ n: ALL_DAY, bytes: 0 }) });
assert.equal((await post(env, good, "192.0.2.5")).status, 429);
env = fresh();
env.REPORTS.m.set("off", { v: "1" });
assert.equal((await post(env, good)).status, 410);
assert.equal((await post({ REPORTS: kv() }, good)).status, 503);
assert.equal(parse(new TextEncoder().encode(good)).files.length, 2);
console.log("report inbox: all checks pass");
