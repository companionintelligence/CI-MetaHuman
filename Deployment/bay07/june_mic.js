'use strict'
// The capability is in the URL fragment. It is never sent to the media server.
const session = location.hash.slice(1)
history.replaceState(null, '', '/')
const statusLine = document.querySelector('#status')
const enable = document.querySelector('#enable')
const talk = document.querySelector('#talk')
const cancel = document.querySelector('#cancel')
const disable = document.querySelector('#disable')
const constraints = {audio: {channelCount: 1, echoCancellation: true, noiseSuppression: true}}
let context = null
let active = null
let loading = false

// The player never learns the ingest address. Consent covers a single fixed code only.
const report = document.querySelector('#report')
const share = document.querySelector('#share')
const disclosure = document.querySelector('#disclosure')
const dismissed = new Set()
let offer = null
function dismissReport() {
  offer = null
  report.hidden = true
}
document.querySelector('#dismiss').onclick = dismissReport
function offerReport(code) {
  if (!session || report.dataset.available !== 'yes' || dismissed.has(code)) return
  dismissed.add(code)
  offer = code
  disclosure.textContent = 'Optional. Send the June ' + code +
    ' error code, time and random event ID to Sentry once. Sentry sees the server IP. No audio, transcript or logs.'
  report.hidden = false
  share.hidden = false
}
share.onclick = async () => {
  const code = offer
  if (!code || share.hidden) return
  share.hidden = true
  disclosure.textContent = 'Sending the error code…'
  try {
    await post({controller: new AbortController()}, '/report', 'share:' + code)
    if (offer === code) disclosure.textContent = 'Error code sent. Future errors stay private.'
  } catch {
    if (offer === code) disclosure.textContent = 'Delivery unconfirmed. No retry will be attempted.'
  }
}
window.addEventListener('pagehide', dismissReport)

function stopTracks(stream) {
  stream?.getTracks().forEach(track => track.stop())
}
function controls() {
  enable.hidden = !!context
  enable.disabled = loading
  disable.hidden = !context || !!active
  talk.hidden = !context
  talk.disabled = !!active?.sending
  talk.setAttribute('aria-pressed', String(!!active && !active.sending))
  cancel.hidden = !active || active.committing
}
function stopCapture(t) {
  clearTimeout(t.limit)
  stopTracks(t.stream)
  t.source?.disconnect()
  t.worklet?.disconnect()
  if (t.worklet) t.worklet.port.onmessage = null
}
function finish(t, message) {
  stopCapture(t)
  clearTimeout(t.timeout)
  t.controller.abort()
  if (t !== active) return
  active = null
  controls()
  statusLine.textContent = message
}
function discard() {
  if (active && !active.committing) finish(active, 'Canceled. Hold to try again.')
}
function turnOff() {
  discard()
  context?.close()
  context = null
  controls()
  statusLine.textContent = 'Microphone off. Enable voice to send held recordings for private transcription.'
}
if (!session || !isSecureContext || !navigator.mediaDevices?.getUserMedia || !window.AudioWorkletNode) {
  enable.disabled = true
  statusLine.textContent = 'Open the private session link in a browser with microphone and AudioWorklet support.'
}
enable.onclick = async () => {
  if (context || loading) return
  loading = true
  controls()
  let next
  try {
    next = new AudioContext({latencyHint: 'interactive'})
    await next.resume()
    await next.audioWorklet.addModule('/capture.js')
    // Permission check only. Never send audio or leave an open track on enable.
    stopTracks(await navigator.mediaDevices.getUserMedia(constraints))
    if (document.hidden) throw Error('Hidden')
    context = next
    statusLine.textContent = 'Hold to speak, then release to send. Escape discards the recording.'
  } catch {
    next?.close()
    if (!document.hidden) offerReport('audio')
    statusLine.textContent = 'Microphone unavailable. Check browser permissions, then retry.'
  } finally {
    loading = false
    controls()
  }
}

async function begin(key) {
  if (!context || active) return
  const t = active = {key, parts: [], count: 0, controller: new AbortController(), rate: context.sampleRate}
  controls()
  statusLine.textContent = 'Starting microphone…'
  try {
    await context.resume()
    if (active !== t || t.sending) return
    const stream = await navigator.mediaDevices.getUserMedia(constraints)
    if (active !== t || t.sending) return stopTracks(stream)
    t.stream = stream
    t.source = context.createMediaStreamSource(stream)
    t.worklet = new AudioWorkletNode(context, 'june-capture', {
      channelCount: 1, channelCountMode: 'explicit', numberOfOutputs: 0,
    })
    t.worklet.port.onmessage = ({data}) => {
      if (active !== t || t.sending) return
      if (t.count + data.length > t.rate * 15) return finish(t, '15 second limit. Try a shorter question.')
      t.parts.push(data)
      t.count += data.length
    }
    t.source.connect(t.worklet)
    t.limit = setTimeout(() => finish(t, '15 second limit. Try a shorter question.'), 15000)
    stream.getAudioTracks()[0].onended = () => {
      if (!t.sending) finish(t, 'Microphone disconnected. Recording discarded.')
    }
    statusLine.textContent = 'Listening. Release to send or press Escape to cancel.'
  } catch {
    if (t === active && !document.hidden) offerReport('audio')
    finish(t, 'Could not start the microphone. Check permission and try again.')
  }
}

async function wav(t) {
  // Render one channel at the recognizer's native rate with browser resampling.
  const size = Math.floor(t.count * 16000 / t.rate)
  const offline = new OfflineAudioContext(1, size, 16000)
  const mono = offline.createBuffer(1, t.count, t.rate)
  let i = 0
  for (const part of t.parts) {
    mono.copyToChannel(part, 0, i)
    i += part.length
  }
  const source = offline.createBufferSource()
  source.buffer = mono
  source.connect(offline.destination)
  source.start()
  const samples = (await offline.startRendering()).getChannelData(0)
  const bytes = new ArrayBuffer(44 + size * 2)
  const v = new DataView(bytes)
  const put = (pos, s) => [...s].forEach((char, j) => v.setUint8(pos + j, char.charCodeAt(0)))
  put(0, 'RIFF')
  v.setUint32(4, bytes.byteLength - 8, true)
  put(8, 'WAVEfmt ')
  v.setUint32(16, 16, true)
  v.setUint16(20, 1, true)
  v.setUint16(22, 1, true)
  v.setUint32(24, 16000, true)
  v.setUint32(28, 32000, true)
  v.setUint16(32, 2, true)
  v.setUint16(34, 16, true)
  put(36, 'data')
  v.setUint32(40, 2 * size, true)
  for (let j = 0; j < size; j++) v.setInt16(44 + j * 2, 32767 * Math.max(-1, Math.min(1, samples[j])), true)
  return bytes
}

async function post(t, path, body) {
  const response = await fetch(path, {
    method: 'POST', body, headers: {'X-June-Session': session, 'Content-Type': path === '/listen' ? 'audio/wav' : 'text/plain'},
    cache: 'no-store', redirect: 'error', signal: t.controller.signal,
  })
  if (!response.ok) throw Error(String(response.status))
  return response.json()
}

async function release(key) {
  const t = active
  if (!t || t.key !== key || t.sending) return
  t.sending = true
  stopCapture(t)
  if (t.count < t.rate * .2) return finish(t, 'Too short. Wait for “Listening” before speaking.')
  controls()
  statusLine.textContent = 'Transcribing…'
  t.timeout = setTimeout(() => finish(t, 'Speech service timeout. Check the player before retrying.'), 12000)
  try {
    const bytes = await wav(t)
    if (active !== t) return
    const {ticket} = await post(t, '/listen', bytes)
    if (active !== t) return
    t.committing = true
    controls()
    const {text} = await post(t, '/commit', ticket)
    finish(t, 'Sent · ' + text)
  } catch (e) {
    if (active === t && e.message !== '409') offerReport('handoff')
    finish(t, e.message === '409' ? 'The game is still processing a turn. Check the stream.' :
      'Unable to send speech. Check the connection and try again.')
  }
}

disable.onclick = turnOff
cancel.onclick = discard
talk.oncontextmenu = e => e.preventDefault()
talk.onpointerdown = e => {
  if (e.button !== 0 || !e.isPrimary || active) return
  e.preventDefault()
  talk.setPointerCapture(e.pointerId)
  begin(e.pointerId)
}
talk.onpointerup = e => release(e.pointerId)
talk.onpointercancel = discard
talk.onlostpointercapture = e => {
  if (active?.key === e.pointerId && !active.sending) discard()
}
talk.onkeydown = e => {
  if (['Space', 'Enter'].includes(e.code)) {
    e.preventDefault()
    if (!e.repeat) begin(e.code)
  }
}
window.addEventListener('keyup', e => release(e.code))
window.addEventListener('keydown', e => { if (e.code === 'Escape') discard() })
window.addEventListener('blur', discard)
window.addEventListener('pagehide', turnOff)
document.addEventListener('visibilitychange', () => { if (document.hidden) turnOff() })
