// Build once, then call the same executable directly for large sweeps.
import { existsSync, mkdirSync, statSync } from 'node:fs'
import { dirname, join, resolve, delimiter } from 'node:path'
import { fileURLToPath } from 'node:url'
import { spawnSync } from 'node:child_process'

const here = dirname(fileURLToPath(import.meta.url))
const root = resolve(here, '../..')
const lib = join(root, 'refs/libvgm')
const tools = join(root, 'out/YM2413-ROM-PCM/tools')
const exe = join(tools, 'replay.exe')
const src = join(here, 'replay.cpp')
const env = { ...process.env }
const pathKey = Object.keys(env).find(k => k.toUpperCase() === 'PATH') ?? 'PATH'
env[pathKey] = (env.MINGW_BIN || 'D:/msys64/mingw64/bin') + delimiter + env[pathKey]

function run(file, args, building = true) {
  const result = spawnSync(file, args, {
    env, windowsHide: true, stdio: ['ignore', building ? 2 : 1, 2]
  })
  if (result.error) throw result.error
  if (result.status !== 0) process.exit(result.status ?? 1)
}

const args = process.argv.slice(2)
const build = args.length === 1 && args[0] === '--build'
if (!build && args.length !== 3) {
  console.error('Usage: node replay.mjs --build | emu2413|nuked|mame input.vgm|input.vgz output.wav')
  process.exit(1)
}
const archives = dir => ['player', 'emu', 'utils'].map(n => join(dir, 'bin', 'libvgm-' + n + '.a'))
let libs = archives(join(lib, 'build'))
if (build || !existsSync(exe) || [src, ...libs].some(f => existsSync(f) && statSync(f).mtimeMs > statSync(exe).mtimeMs)) {
  mkdirSync(tools, { recursive: true })
  if (!libs.every(f => existsSync(f)) || env.REPLAY_LOCAL_BUILD === '1') {
    const local = join(tools, 'libvgm')
    run('cmake', ['-S', lib, '-B', local, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
      '-DBUILD_LIBAUDIO=OFF', '-DBUILD_PLAYER=OFF', '-DBUILD_VGM2WAV=OFF',
      '-DUSE_SANITIZERS=OFF', '-DSNDEMU__ALL=OFF', '-DSNDEMU_YM2413_ALL=ON'])
    run('cmake', ['--build', local, '--target', 'vgm-player', 'vgm-emu', 'vgm-utils'])
    libs = archives(local)
  }
  run('g++', ['-std=c++17', '-O3', '-s', '-static', '-DHAVE_STDINT_H', '-DVGM_LITTLE_ENDIAN',
    '-I', lib, src, ...libs, '-lz', '-liconv', '-lws2_32', '-o', exe])
}
if (!build) {
  mkdirSync(dirname(resolve(args[2])), { recursive: true })
  run(exe, args, false)
}
