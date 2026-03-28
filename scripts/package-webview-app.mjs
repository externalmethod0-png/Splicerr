import { access, cp, mkdir, rm } from 'node:fs/promises'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const scriptDir = path.dirname(fileURLToPath(import.meta.url))
const rootDir = path.resolve(scriptDir, '..')
const nativeConfig =
  process.env.SPLICERR_NATIVE_CONFIG ??
  process.env.REAGIT_NATIVE_CONFIG ??
  'Release'
const outputRoot = path.join(rootDir, 'standalone-dist')
const nativeOutputDir = path.join(outputRoot, 'UserPlugins')
const installDocSource = path.join(rootDir, 'docs', 'webview-local-app-install.md')
const installDocOutput = path.join(outputRoot, 'INSTALL.md')
const readinessDocSource = path.join(rootDir, 'docs', 'commercial-release-readiness.md')
const readinessDocOutput = path.join(outputRoot, 'COMMERCIAL_RELEASE_READINESS.md')
const noticesDocSource = path.join(rootDir, 'docs', 'third-party-notices.md')
const noticesDocOutput = path.join(outputRoot, 'THIRD_PARTY_NOTICES.md')
const nativeBuildDir = path.join(rootDir, 'build', 'native-host', nativeConfig)
const pluginExtension = process.platform === 'win32' ? '.dll' : '.dylib'
const nativePluginFilename =
  nativeConfig.toLowerCase() === 'debug'
    ? `reaper_splicerr_debug${pluginExtension}`
    : `reaper_splicerr${pluginExtension}`
const nativePluginSource = path.join(nativeBuildDir, nativePluginFilename)

async function ensureExists(targetPath) {
  await access(targetPath)
}

await rm(outputRoot, {
  force: true,
  maxRetries: 10,
  recursive: true,
  retryDelay: 250,
})
await mkdir(nativeOutputDir, { recursive: true })

await ensureExists(nativePluginSource)

await cp(nativePluginSource, path.join(nativeOutputDir, nativePluginFilename), {
  force: true,
})
await cp(installDocSource, installDocOutput, { force: true })
await cp(readinessDocSource, readinessDocOutput, { force: true })
await cp(noticesDocSource, noticesDocOutput, { force: true })

console.log('Packaged standalone Splicerr bundle:')
console.log(`  UserPlugins: ${nativeOutputDir}`)
console.log(`  Runtime    : ${nativePluginFilename}`)
console.log('  Frontend   : embedded into the plugin DLL')
