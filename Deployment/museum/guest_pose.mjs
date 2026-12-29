// Bake the four authored visitors in a relaxed pose with the Avatar checkout's Three.js.
// Emit only geometry, the base colour map, and ground-relative metres. No runtime glTF loader.
import { readFileSync, writeFileSync } from 'node:fs'
import { join, resolve } from 'node:path'
import { pathToFileURL } from 'node:url'
import { execFileSync } from 'node:child_process'

const [checkout, output] = process.argv.slice(2)
const lib = new URL(pathToFileURL(resolve(checkout, 'packages/core/node_modules/three')) + '/')
const { AnimationMixer, Vector3 } = await import(new URL('build/three.module.js', lib))
const { GLTFLoader } = await import(new URL('examples/jsm/loaders/GLTFLoader.js', lib))
const { MeshoptDecoder } = await import(new URL('examples/jsm/libs/meshopt_decoder.module.js', lib))
const loader = new GLTFLoader().setMeshoptDecoder(MeshoptDecoder)
globalThis.ProgressEvent ??= Event
const parse = bytes => loader.parseAsync(Uint8Array.from(bytes).buffer, '')

for (const [room, file] of [
  ['1960', 'Business_Female_01'], ['1970', 'Business_Male_07'],
  ['1980', 'Male_Adult_12'], ['1990', 'Construction_Female_01']
]) {
  const prefix = 'museum-' + room + 's-guest'
  const bytes = readFileSync(join(checkout, 'assets/avatars/rocketbox', file + '.low.glb'))
  const end = 20 + bytes.readUInt32LE(12)
  const json = JSON.parse(bytes.toString('utf8', 20, end))
  const { textures, images, materials, bufferViews } = json
  for (const mat of materials) {
    const tex = textures[mat.pbrMetallicRoughness.baseColorTexture.index]
    const { bufferView } = images[tex.extensions.EXT_texture_webp.source]
    const { byteOffset, byteLength } = bufferViews[bufferView]
    const input = bytes.subarray(end + 8 + byteOffset, end + 8 + byteOffset + byteLength)
    const name = prefix + '-' + materials.indexOf(mat) + '.png'
    execFileSync('ffmpeg', ['-v', 'error', '-i', 'pipe:0', '-frames:v', '1', join(output, name)], {input})
    // Geometry is skinned on the CPU once here. Keep the texture name on the material.
    mat.pbrMetallicRoughness = {}
    mat.name = name
    delete mat.normalTexture
    delete mat.occlusionTexture
    delete mat.emissiveTexture
  }
  for (const mesh of json.meshes) {
    delete mesh.weights
    for (const p of mesh.primitives) delete p.targets
  }
  delete json.images
  delete json.textures
  const plain = Buffer.from(JSON.stringify(json))
  const head = Buffer.from(bytes.subarray(0, 20))
  const padded = Buffer.concat([plain, Buffer.alloc((4 - plain.length % 4) % 4, 32)])
  head.writeUInt32LE(20 + padded.length + bytes.length - end, 8)
  head.writeUInt32LE(padded.length, 12)
  const {scene} = await parse(Buffer.concat([head, padded, bytes.subarray(end)]))
  const sex = file.includes('Female') ? 'female' : 'male'
  const {animations} = await parse(readFileSync(join(checkout, 'assets/animations/rocketbox', 'rocketbox-anims-' + sex + '.glb')))
  const pose = animations.find(a => a.name === 'idle_breathe')
  pose.tracks = pose.tracks.filter(t => scene.getObjectByName(t.name.split('.')[0]))
  const mixer = new AnimationMixer(scene)
  mixer.clipAction(pose).play()
  mixer.update(.45)
  scene.updateMatrixWorld(true)
  const meshes = []
  const p = new Vector3()
  const bone = n => scene.getObjectByName('Bip01_L_' + n).getWorldPosition(new Vector3())
  const toe = bone('Toe0').sub(bone('Foot'))
  const yaw = -Math.atan2(toe.x, toe.z)
  const up = new Vector3(0, 1, 0)
  const foot = bone('Foot').lerp(scene.getObjectByName('Bip01_R_Foot').getWorldPosition(new Vector3()), .5)
  let low = Infinity, high = -Infinity
  scene.traverse(mesh => {
    if (!mesh.isSkinnedMesh) return
    const { position, uv } = mesh.geometry.attributes
    mesh.skeleton.update()
    const data = { name: file, texture: mesh.material.name, transparent: mesh.material.transparent || mesh.material.alphaTest > 0,
      unlit: true, positions: [], normals: [], uvs: [], colors: [], indices: [...mesh.geometry.index.array],
      pivot: [0, 0, 0], axis: [0, 1, 0], kind: 'guest', drive: '' }
    for (let i = 0; i < position.count; i++) {
      mesh.getVertexPosition(i, p).applyMatrix4(mesh.matrixWorld).sub(foot).applyAxisAngle(up, yaw)
      low = Math.min(low, p.y)
      high = Math.max(high, p.y)
      data.positions.push(p.x, p.y, p.z)
      data.normals.push(0, 1, 0)
      data.colors.push(1, 1, 1)
      data.uvs.push(uv.getX(i), uv.getY(i))
    }
    meshes.push(data)
  })
  if (!(high - low > 1.35 && high - low < 2.1)) throw Error(file + ' height ' + (high - low))
  for (const mesh of meshes)
    for (let i = 1; i < mesh.positions.length; i += 3) mesh.positions[i] -= low
  writeFileSync(join(output, prefix + '.json'), JSON.stringify(meshes))
  console.log(file, meshes.length, high - low, yaw)
}
