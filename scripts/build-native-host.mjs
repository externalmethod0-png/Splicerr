import { cp, mkdir, rm } from 'node:fs/promises'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { spawnSync } from 'node:child_process'

const scriptDir = path.dirname(fileURLToPath(import.meta.url))
const rootDir = path.resolve(scriptDir, '..')
const sourceDir = path.join(rootDir, 'webview original')
const buildDir = path.join(rootDir, 'build', 'native-host')
const frontendOutputDir = path.join(rootDir, 'dist')
const standaloneUserPluginsDir = path.join(rootDir, 'standalone-dist', 'UserPlugins')
const legacyStandalonePluginTarget = path.join(standaloneUserPluginsDir, 'reasounds.dll')
const embeddedAppSource = path.join(
  buildDir,
  'generated',
  'embedded_reaper_react.cpp',
)

function getArgValue(flag) {
  const index = process.argv.indexOf(flag)

  if (index === -1 || index === process.argv.length - 1) {
    return null
  }

  return process.argv[index + 1]
}

function run(command, args) {
  const result = spawnSync(command, args, {
    cwd: rootDir,
    stdio: 'inherit',
  })

  if (result.error) {
    throw result.error
  }

  if (result.status !== 0) {
    throw new Error(`${command} ${args.join(' ')} failed with exit code ${result.status}`)
  }
}

function runNpmScript(scriptName) {
  const npmExecPath = process.env.npm_execpath

  if (npmExecPath) {
    run(process.execPath, [npmExecPath, 'run', scriptName])
    return
  }

  const npmCommand = process.platform === 'win32' ? 'npm.cmd' : 'npm'
  run(npmCommand, ['run', scriptName])
}

async function syncStandalonePlugin(config) {
  const standalonePluginFilename =
    config.toLowerCase() === 'debug'
      ? 'reaper_reasounds_debug.dll'
      : 'reaper_reasounds.dll'
  const nativePluginSource = path.join(buildDir, config, standalonePluginFilename)
  const standalonePluginTarget = path.join(standaloneUserPluginsDir, standalonePluginFilename)
  await mkdir(standaloneUserPluginsDir, { recursive: true })
  await rm(legacyStandalonePluginTarget, { force: true })
  await cp(nativePluginSource, standalonePluginTarget, { force: true })
  console.log(`Synced standalone plugin DLL: ${standalonePluginTarget}`)
}

const config = getArgValue('--config') ?? process.env.REAGIT_NATIVE_CONFIG ?? 'Release'
const target =
  getArgValue('--target') ??
  (config.toLowerCase() === 'debug' ? 'reaper_react_debug' : 'reaper_react')
const skipFrontendBuild =
  process.argv.includes('--skip-frontend-build') ||
  process.env.REAGIT_SKIP_FRONTEND_BUILD === '1'

if (!skipFrontendBuild) {
  runNpmScript('build')
}

run('node', [
  path.join(rootDir, 'scripts', 'build-embedded-react-app.mjs'),
  '--out',
  embeddedAppSource,
])

if (process.platform === 'win32') {
  const arch = getArgValue('--arch') ?? process.env.REAGIT_NATIVE_ARCH ?? 'x64'
  const staleLoaderOutput = path.join(buildDir, config, 'WebView2Loader.dll')

  run('cmake', [
    '-S',
    sourceDir,
    '-B',
    buildDir,
    '-G',
    'Visual Studio 17 2022',
    '-A',
    arch,
    `-DREAPER_REACT_EMBED_CPP=${embeddedAppSource}`,
  ])
  run('cmake', ['--build', buildDir, '--config', config, '--target', target])
  await rm(staleLoaderOutput, { force: true })
  await syncStandalonePlugin(config)

  console.log('Built native ReaSounds host:')
  console.log(`  Target : ${target}`)
  console.log(`  Config : ${config}`)
  console.log(`  Embedded frontend source : ${embeddedAppSource}`)
  console.log(`  Frontend build input     : ${frontendOutputDir}`)
  console.log('  Runtime assets           : embedded into the plugin DLL')
  console.log('  Loader                   : statically linked into the plugin DLL')
} else {
  run('cmake', [
    '-S',
    sourceDir,
    '-B',
    buildDir,
    `-DCMAKE_BUILD_TYPE=${config}`,
    `-DREAPER_REACT_EMBED_CPP=${embeddedAppSource}`,
  ])
  run('cmake', ['--build', buildDir, '--config', config, '--target', target])
  await syncStandalonePlugin(config)

  console.log('Built native ReaSounds host:')
  console.log(`  Target : ${target}`)
  console.log(`  Config : ${config}`)
  console.log(`  Embedded frontend source : ${embeddedAppSource}`)
  console.log(`  Frontend build input     : ${frontendOutputDir}`)
  console.log('  Runtime assets           : embedded into the plugin DLL')
}
