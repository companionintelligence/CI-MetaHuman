// Run the shipped player script without a browser, audio devices, credentials or network access.
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const vm = require('node:vm')
const {test} = require('node:test')
const script = fs.readFileSync(path.join(__dirname, 'june_mic.js'), 'utf8')

function player(available, fail = false) {
  const calls = []
  const controls = {}
  const listeners = {}
  const sandbox = {
    location: {hash: '#fixture'},
    history: {replaceState() {}},
    window: {
      AudioWorkletNode: class {},
      addEventListener(name, f) { (listeners[name] ??= []).push(f) },
    },
    isSecureContext: true,
    navigator: {mediaDevices: {getUserMedia() {throw Error('private text')}}},
    AudioContext: class {
      async resume() { throw Error('private text') }
      close() {}
    },
    document: {
      querySelector(id) {
        return controls[id] ??= {dataset: {available}, hidden: true, setAttribute() {}}
      },
      addEventListener() {},
    },
    AbortController,
    fetch: async (route, options) => {
      calls.push([route, options])
      return {ok: !fail, json: async () => ({})}
    },
  }
  vm.runInNewContext(script, sandbox)
  return {controls, calls, listeners, sandbox}
}

test('no report without operator and per-failure consent', async () => {
  for (const available of ['no', 'yes']) {
    const {controls, calls} = player(available)
    await controls['#enable'].onclick()
    assert.equal(controls['#report'].hidden, available !== 'yes')
    assert.equal(calls.length, 0)
    controls['#dismiss'].onclick()
    await controls['#share'].onclick()
    assert.equal(calls.length, 0)
  }
})

test('share once sends a fixed code to loopback only', async () => {
  for (const fail of [false, true]) {
    const {controls, calls, sandbox, listeners} = player('yes', fail)
    await controls['#enable'].onclick()
    assert.match(controls['#disclosure'].textContent, /Sentry/)
    await controls['#share'].onclick()
    await controls['#share'].onclick()
    assert.equal(calls.length, 1)
    assert.equal(calls[0][0], '/report')
    assert.equal(calls[0][1].body, 'share:audio')
    assert.equal(calls[0][1].redirect, 'error')
    assert.match(controls['#disclosure'].textContent, fail ? /unconfirmed/ : /sent/)
    sandbox.offerReport('handoff')
    listeners.pagehide.forEach(listener => listener())
    await controls['#share'].onclick()
    assert.equal(calls.length, 1)
  }
})
