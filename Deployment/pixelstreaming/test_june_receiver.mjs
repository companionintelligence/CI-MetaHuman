// Run with node --test Deployment/pixelstreaming/test_june_receiver.mjs.
// Exercise the shipped script with no sockets, browser, devices or wall-clock sleeps.
import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import test from 'node:test'
import { runInNewContext } from 'node:vm'

const html = readFileSync(new URL('june-receiver.html', import.meta.url), 'utf8')
const source = html.match(/<script>([\s\S]*?)<\/script>/)[1]
const settle = () => new Promise(resolve => setImmediate(resolve))
const list = { type: 'streamerList', ids: ['June'] }
const offer = { type: 'offer', sdp: 'simulated SDP' }

function mount({ query = '', protocol = 'https:', codecs = ['H264', 'VP8', 'rtx', 'H264', 'AV1'] } = {}) {
  let now = 0
  const timers = new Map()
  const sent = []
  const inbound = []
  const tab = { reloads: 0, requests: [], sent, inbound }
  const status = { hidden: false }
  const button = { hidden: true }
  const video = {
    controls: false,
    async play() {},
    requestVideoFrameCallback(fn) { tab.frame = fn }
  }
  const window = { addEventListener(name, fn) { tab[name] = fn } }
  const channels = ['audio', 'video'].map(kind => ({
    receiver: { track: { kind } },
    setCodecPreferences(items) { this.selected = Array.from(items, c => c.mimeType) }
  }))
  class Socket {
    constructor(url) { tab.socket = this; this.url = url; this.closes = 0 }
    send(body) { sent.push(JSON.parse(body)) }
    close() { this.closes++ }
  }
  class Peer {
    constructor(options) { tab.peer = this; this.options = options; this.closes = 0 }
    async setRemoteDescription(description) { this.remoteDescription = description }
    getTransceivers() { return channels }
    async createAnswer() { return { type: 'answer', sdp: 'receive only' } }
    async setLocalDescription(description) { this.localDescription = description }
    async addIceCandidate(candidate) { inbound.push(candidate) }
    close() { this.closes++ }
  }
  const capture = opts => tab.requests.push(opts)
  runInNewContext(source, {
    window, URLSearchParams, WebSocket: Socket, RTCPeerConnection: Peer,
    document: { querySelector: selector => ({ video, button, p: status })[selector] },
    location: { protocol, host: 'example.invalid:1234', search: query, reload() { tab.reloads++ } },
    navigator: { mediaDevices: { getUserMedia: capture, getDisplayMedia: capture, enumerateDevices: capture } },
    RTCRtpReceiver: { getCapabilities: () => ({ codecs: codecs.map(c => ({ mimeType: 'video/' + c })) }) },
    MediaStream: class { tracks = []; addTrack(track) { this.tracks.push(track) } },
    performance: { timeOrigin: 1000, now: () => now },
    setTimeout(fn, delay) { timers.set(fn, now + delay); return fn },
    clearTimeout(fn) { timers.delete(fn) }
  }, { filename: 'june-receiver.html' })
  const advance = ms => {
    now += ms
    for (const [fn, deadline] of timers) {
      if (deadline <= now) { timers.delete(fn); fn() }
    }
  }
  const send = async (...messages) => {
    for (const msg of messages) tab.socket.onmessage({ data: JSON.stringify(msg) })
    await settle()
  }
  return Object.assign(tab, { video, status, button, channels, marks: window.juneTiming, advance, send })
}

test('slow startup selects one streamer and suppresses stale polls and duplicate subscriptions', async () => {
  const t = mount()
  assert.equal(t.socket.url, 'wss://example.invalid:1234/')
  t.advance(18_000)
  t.socket.onopen()
  await t.send({ type: 'streamerList', ids: [] })
  t.advance(120)
  await t.send({ type: 'streamerList', ids: [] }, list, list)
  t.advance(120)
  assert.deepEqual(t.sent, [
    { type: 'listStreamers' }, { type: 'listStreamers' }, { type: 'subscribe', streamerId: 'June' }
  ])
  assert.equal(t.marks.socket, 19_000)
  assert.equal(t.marks.subscription, 19_120)
  assert.equal(t.peer.closes, 0)
})

test('a strict H264 offer keeps both H264 profiles, handles ICE in order and receives only', async () => {
  const t = mount({ query: '?PreferredCodec=VP8&RequireCodec=H264', protocol: 'http:' })
  assert.equal(t.socket.url, 'ws://example.invalid:1234/')
  assert.equal(t.peer.options.iceServers.length, 0)
  t.socket.onopen()
  await t.send(list, { type: 'iceCandidate', candidate: 'early' })
  assert.deepEqual(t.inbound, [])
  await t.send(offer, { type: 'iceCandidate', candidate: 'later' }, { type: 'ping', time: 42 })
  assert.deepEqual(t.inbound, ['early', 'later'])
  assert.deepEqual(t.channels[1].selected, ['video/H264', 'video/H264', 'video/rtx'])
  assert.deepEqual(t.channels.map(c => c.direction), ['recvonly', 'recvonly'])
  assert.equal(t.sent.find(m => m.type === 'answer')?.sdp, 'receive only')
  assert.deepEqual(t.sent.at(-1), { type: 'pong', time: 42 })
  t.peer.onicecandidate({ candidate: 'outbound' })
  t.peer.onicecandidate({ candidate: null })
  assert.deepEqual(t.sent.filter(m => m.type === 'iceCandidate'), [{ type: 'iceCandidate', candidate: 'outbound' }])
  assert.deepEqual(t.requests, [])
})

test('track arrival and connection do not count as a presented frame', async () => {
  const t = mount({ query: '?PreferredCodec=VP8' })
  t.socket.onopen()
  await t.send(list, offer)
  assert.equal(t.channels[1].selected[0], 'video/VP8')
  assert.ok(t.channels[1].selected.includes('video/H264'))
  t.advance(17)
  t.peer.connectionState = 'connected'
  t.peer.onconnectionstatechange()
  t.peer.ontrack({ track: { kind: 'audio' }, receiver: {} })
  t.advance(8)
  const receiver = { set jitterBufferTarget(value) { throw Error('Unsupported hint') } }
  t.peer.ontrack({ track: { kind: 'video' }, receiver })
  assert.deepEqual(t.video.srcObject.tracks.map(c => c.kind), ['audio', 'video'])
  assert.equal(t.marks.frame, undefined)
  t.advance(195)
  t.frame()
  assert.equal(t.marks.peer, 1017)
  assert.equal(t.marks.audio, 1017)
  assert.equal(t.marks.video, 1025)
  assert.equal(t.marks.frame, 1220)
  assert.ok(t.video.controls && t.status.hidden)
  t.peer.onconnectionstatechange()
  assert.equal(t.marks.peer, 1017)
  t.advance(21_000)
  assert.equal(t.peer.closes, 0)
  assert.deepEqual(t.requests, [])
  t.video.srcObject.tracks[0].onended()
  assert.equal(t.video.srcObject, null)
  assert.equal(t.status.hidden, false)
  assert.equal(t.button.textContent, 'Reconnect')
})

test('autoplay denial permits a user gesture without a capture request or premature timeout', async () => {
  const t = mount()
  let attempts = 0
  t.video.play = async () => { if (++attempts === 1) throw Error('NotAllowedError') }
  t.peer.ontrack({ track: { kind: 'video' }, receiver: {} })
  await settle()
  assert.equal(t.button.hidden, false)
  t.advance(21_000)
  assert.equal(t.peer.closes, 0)
  t.button.onclick()
  await settle()
  assert.equal(attempts, 2)
  assert.equal(t.button.hidden, true)
  t.frame()
  t.advance(21_000)
  assert.equal(t.peer.closes, 0)
  assert.deepEqual(t.requests, [])
})

test('Play rearms the first-frame deadline if the stream stalls after autoplay denial', async () => {
  const t = mount()
  t.video.play = async () => { throw Error('NotAllowedError') }
  t.peer.ontrack({ track: { kind: 'video' }, receiver: {} })
  await settle()
  t.advance(30_000)
  t.video.play = async () => {}
  t.button.onclick()
  await settle()
  t.advance(19_999)
  assert.equal(t.peer.closes, 0)
  t.advance(2)
  assert.equal(t.peer.closes, 1)
  assert.equal(t.button.textContent, 'Reconnect')
})

test('teardown during negotiation prevents late answers and repeated shutdown', async () => {
  const t = mount()
  let finish
  t.peer.createAnswer = () => new Promise(resolve => { finish = resolve })
  t.socket.onopen()
  await t.send(list, offer)
  t.pagehide()
  t.socket.onclose()
  finish({ type: 'answer', sdp: 'too late' })
  await settle()
  t.peer.onicecandidate({ candidate: 'late' })
  t.advance(25_000)
  assert.deepEqual(t.sent.map(m => m.type), ['listStreamers', 'subscribe'])
  assert.equal(t.marks.answer, undefined)
  assert.equal(t.peer.localDescription, undefined)
  assert.equal(t.peer.closes, 1)
  assert.equal(t.socket.closes, 1)
  assert.equal(t.video.srcObject, null)
  assert.equal(t.button.hidden, true)
})

for (const [reason, fail] of Object.entries({
  timeout: t => t.advance(20_001),
  'ambiguous stream': t => t.send({ type: 'streamerList', ids: ['a', 'b'] }),
  'failed subscription': t => t.send({ type: 'subscribeFailed' }),
  'unsupported SFU': t => t.send(list, { ...offer, sfu: true }),
  'unavailable strict codec': t => t.send(list, offer),
  'unsupported strict selection API': t => {
    delete t.channels[1].setCodecPreferences
    return t.send(list, offer)
  },
  'rejected offer': t => {
    t.peer.setRemoteDescription = async () => { throw Error('Rejected SDP') }
    return t.send(list, offer)
  },
  'too many queued candidates': async t => {
    const batch = Array.from({ length: 128 }, (_, i) => ({ type: 'iceCandidate', candidate: String(i) }))
    await t.send(...batch)
    assert.equal(t.peer.closes, 0)
    await t.send({ type: 'iceCandidate', candidate: 'overflow' })
  },
  'malformed message': t => t.socket.onmessage({ data: '{' }),
  'failed peer': t => { t.peer.connectionState = 'failed'; t.peer.onconnectionstatechange() },
  'closed socket': t => t.socket.onclose()
})) {
  test(reason + ' offers an explicit reconnect and never sends an answer', async () => {
    const t = mount({ query: '?RequireCodec=H264', codecs: reason === 'unavailable strict codec' ? ['VP8'] : undefined })
    t.socket.onopen()
    await fail(t)
    await settle()
    assert.equal(t.peer.closes, 1)
    assert.equal(t.socket.closes, 1)
    assert.ok(!t.status.hidden && !t.button.hidden)
    assert.equal(t.button.textContent, 'Reconnect')
    assert.equal(t.sent.some(m => m.type === 'answer'), false)
    t.button.onclick()
    assert.equal(t.reloads, 1)
  })
}
