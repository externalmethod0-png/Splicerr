import { access, cp, mkdir, rm } from 'node:fs/promises'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { spawnSync } from 'node:child_process'

const scriptDir = path.dirname(fileURLToPath(import.meta.url))
const rootDir = path.resolve(scriptDir, '..')
const standaloneDir = path.join(rootDir, 'standalone-dist')
const hostSourceDir = path.join(rootDir, 'webview original')
const releaseDir = path.join(rootDir, 'release')
const stageDir = path.join(releaseDir, '.stage')

async function ensureExists(targetPath) {
  await access(targetPath)
}

function runPowerShell(command) {
  const result = spawnSync(
    'powershell',
    ['-NoProfile', '-Command', command],
    {
      cwd: rootDir,
      stdio: 'inherit',
    },
  )

  if (result.status !== 0) {
    throw new Error(`PowerShell command failed with exit code ${result.status}`)
  }
}

async function createArchive(name, sourcePath) {
  const stageTarget = path.join(stageDir, name)
  const zipPath = path.join(releaseDir, `${name}.zip`)

  await cp(sourcePath, stageTarget, { force: true, recursive: true })
  runPowerShell(
    `Compress-Archive -Path '${stageTarget.replace(/'/g, "''")}' -DestinationPath '${zipPath.replace(/'/g, "''")}' -Force`,
  )

  console.log(`Created archive: ${zipPath}`)
}

await ensureExists(standaloneDir)
await rm(releaseDir, { force: true, recursive: true })
await mkdir(stageDir, { recursive: true })

await createArchive('ReaSounds-standalone-windows-x64', standaloneDir)
await createArchive(
  'ReaSounds-userplugins-windows-x64',
  path.join(standaloneDir, 'UserPlugins'),
)
await createArchive(
  'ReaSounds-embedded-webview-host-src',
  hostSourceDir,
)

await rm(stageDir, { force: true, recursive: true })

console.log(`Release archives are ready in: ${releaseDir}`)
