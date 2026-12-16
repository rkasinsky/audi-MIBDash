// Exercise the JS shipped in flash, including the phone losing contact with the ESP.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import vm from 'node:vm';

const source = readFileSync(new URL('../audi_crec_esp32c3/portal_page.h', import.meta.url), 'utf8');
const js = source.split('<script>')[1].split('</script>')[0];
const fields = {state: {dataset: {}}, rpm: {}, detail: {}};
let tick, visibility, now = 1000, result = {state: 'connected', rpm: 800};
const document = {
  hidden: false,
  getElementById: id => fields[id],
  addEventListener: (name, cb) => { if (name === 'visibilitychange') visibility = cb; },
};
vm.runInNewContext(js, {
  document, AbortController, setTimeout, clearTimeout,
  Date: {now: () => now},
  setInterval: (cb, interval) => { assert.equal(interval, 500); tick = cb; },
  fetch: async (url, options) => {
    assert.equal(url, '/status');
    assert.equal(options.cache, 'no-store');
    if (result === null) throw Error('network down');
    return {ok: true, json: async () => result};
  },
});
const flush = () => new Promise(resolve => setImmediate(resolve));
await flush();
assert.equal(fields.rpm.textContent, '800');
assert.equal(fields.state.dataset.mode, 'ok');
for (const [state, rpm, expected] of [
  ['connected', 0, '0'], ['connected', null, '—'], ['lost', 800, '—'],
  ['init', 800, '—'], ['scanning', null, '—'], ['connected', 1250, '1250'],
]) {
  result = {state, rpm};
  tick();
  await flush();
  assert.equal(fields.rpm.textContent, expected);
}
document.hidden = true;
visibility();
assert.equal(fields.rpm.textContent, '—');
document.hidden = false;
visibility();
await flush();
assert.equal(fields.rpm.textContent, '1250');
now += 2200;
tick();
assert.equal(fields.rpm.textContent, '—');
await flush();
result = null;
tick();
await flush();
assert.equal(fields.state.dataset.mode, 'err');
assert.equal(fields.rpm.textContent, '—');
console.log('Portal JS: live RPM, zero, stale, reconnect, background and offline OK');
