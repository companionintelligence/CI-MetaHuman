#!/usr/bin/env node
// Isolated real-ASR test. A Chrome file device replaces the microphone.
// The inbox has no attached renderer and is removed on exit.
const fs = require('node:fs')
const os = require('node:os')
const path = require('node:path')
const {spawn} = require('node:child_process')
const {once} = require('node:events')
const readline = require('node:readline')
const {chromium} = require('playwright')
const files = process.argv.slice(2).map(p => path.resolve(p))
if (!files.length || !process.env.JUNE_BRIDGE_TOKEN) {
  throw Error('Set JUNE_BRIDGE_TOKEN, then pass one or more consented mono PCM16 WAV paths.')
}
function seconds(file) {
  const bytes = fs.readFileSync(file)
  if (bytes.toString('ascii', 0, 4) !== 'RIFF' || bytes.toString('ascii', 8, 12) !== 'WAVE'
    || bytes.readUInt16LE(20) !== 1 || bytes.readUInt16LE(22) !== 1 || bytes.readUInt16LE(34) !== 16) {
    throw Error('Expected mono PCM16 WAV')
  }
  const at = bytes.indexOf(Buffer.from('data'), 36)
  if (at < 0) throw Error('WAV data chunk missing')
  const duration = bytes.readUInt32LE(at+4) / bytes.readUInt32LE(28)
  if (duration < .35 || duration > 14) throw Error('Use a clip between .35 and 14 seconds')
  return duration
}

async function testFile(file, url, inbox) {
  const hold = Math.round(seconds(file) * 1000) + 80
  const env = {...process.env}
  delete env.JUNE_BRIDGE_TOKEN
  const browser = await chromium.launch({
    channel: 'chrome', headless: true, env,
    args: ['--use-fake-device-for-media-stream', '--use-fake-ui-for-media-stream',
           '--use-file-for-fake-audio-capture=' + file + '%noloop', '--disable-background-networking']
  })
  try {
    const page = await browser.newPage()
    page.setDefaultTimeout(25000)
    const origin = new URL(url).origin
    await page.route('**/*', route => new URL(route.request().url()).origin === origin ?
      route.continue() : route.abort())
    await page.addInitScript(() => {
      const original = navigator.mediaDevices.getUserMedia.bind(navigator.mediaDevices)
      window.inputTracks = []
      navigator.mediaDevices.getUserMedia = async options => {
        const stream = await original(options)
        window.inputTracks.push(...stream.getTracks())
        return stream
      }
    })
    await page.goto(url)
    await page.click('#enable')
    const button = page.locator('#talk')
    await button.waitFor()
    await button.focus()
    await page.keyboard.down('Space')
    await page.waitForFunction(() => document.querySelector('#status').textContent.startsWith('Listening'))
    await page.waitForTimeout(hold)
    const release = Date.now()
    await page.keyboard.up('Space')
    await page.waitForFunction(() => !document.querySelector('#talk').disabled &&
      document.querySelector('#talk').getAttribute('aria-pressed') === 'false')
    const elapsed = Date.now() - release
    const status = await page.locator('#status').textContent()
    if (!status.startsWith('Sent · ')) throw Error(status)
    if (!await page.evaluate(() => window.inputTracks.length >= 2 &&
      window.inputTracks.every(track => track.readyState === 'ended'))) throw Error('Open capture track')
    const target = path.join(inbox, 'visitor.utf8')
    const text = fs.readFileSync(target, 'utf8')
    if (!text || status !== 'Sent · ' + text) throw Error('Transcript mismatch')
    fs.unlinkSync(target)
    console.log(JSON.stringify({file:path.basename(file),releaseToInboxMs:elapsed,tracksClosed:true,text}))
  } finally {
    await browser.close()
  }
}

async function main() {
  const root = fs.mkdtempSync(path.join(os.tmpdir(), 'june-voice-check-'))
  const child = spawn('python3', [path.join(__dirname,'june_mic.py'),
    '--port', process.env.JUNE_TEST_PORT || '18952', '--stt-port', process.env.JUNE_STT_PORT || '15880'], {
    env:{...process.env,MHLLM_TRANSCRIPT_DIR:root},stdio:['ignore','pipe','inherit']
  })
  try {
    const lines = readline.createInterface({input:child.stdout})
    let url
    for await (const line of lines) {
      if (line.startsWith('http://127.0.0.1:')) { url = line; break }
    }
    if (!url) throw Error('No private player session')
    for (const file of files) await testFile(file,url,root)
  } finally {
    if (child.exitCode === null && child.signalCode === null) {
      const ended = once(child,'exit')
      child.kill('SIGTERM')
      await ended
    }
    fs.rmSync(root,{recursive:true,force:true})
  }
}
main().catch(e=>{ console.error(e.message); process.exitCode=1 })
