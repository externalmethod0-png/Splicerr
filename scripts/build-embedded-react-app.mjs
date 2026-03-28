import { mkdir, readdir, readFile, writeFile } from 'node:fs/promises'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const scriptDir = path.dirname(fileURLToPath(import.meta.url))
const rootDir = path.resolve(scriptDir, '..')

function getArgValue(flag) {
  const index = process.argv.indexOf(flag)

  if (index === -1 || index === process.argv.length - 1) {
    return null
  }

  return process.argv[index + 1]
}

function toPosixPath(value) {
  return value.split(path.sep).join('/')
}

function sanitizeSymbolName(relativePath) {
  let sanitized = relativePath
    .replace(/[^a-zA-Z0-9]+/g, '_')
    .replace(/^_+|_+$/g, '')
    .replace(/_+/g, '_')

  if (!sanitized) {
    sanitized = 'root'
  }

  if (!/^[A-Za-z_]/.test(sanitized)) {
    sanitized = `_${sanitized}`
  }

  return sanitized
}

function getMimeType(relativePath) {
  const extension = path.extname(relativePath).toLowerCase()

  switch (extension) {
    case '.html':
      return 'text/html; charset=utf-8'
    case '.js':
    case '.mjs':
      return 'application/javascript; charset=utf-8'
    case '.css':
      return 'text/css; charset=utf-8'
    case '.json':
      return 'application/json; charset=utf-8'
    case '.svg':
      return 'image/svg+xml'
    case '.png':
      return 'image/png'
    case '.jpg':
    case '.jpeg':
      return 'image/jpeg'
    case '.gif':
      return 'image/gif'
    case '.webp':
      return 'image/webp'
    case '.ico':
      return 'image/x-icon'
    case '.woff':
      return 'font/woff'
    case '.woff2':
      return 'font/woff2'
    case '.ttf':
      return 'font/ttf'
    case '.txt':
      return 'text/plain; charset=utf-8'
    case '.map':
      return 'application/json; charset=utf-8'
    default:
      return 'application/octet-stream'
  }
}

function formatByteArray(buffer) {
  const lines = []

  for (let index = 0; index < buffer.length; index += 16) {
    const chunk = buffer
      .subarray(index, index + 16)
      .map((value) => `0x${value.toString(16).padStart(2, '0')}`)
      .join(', ')

    lines.push(`  ${chunk}`)
  }

  return lines.length > 0 ? lines.join(',\n') : '  0x00'
}

async function collectAssetFiles(directory, relativePrefix = '') {
  const entries = await readdir(directory, { withFileTypes: true })
  const files = []

  for (const entry of entries.sort((left, right) => left.name.localeCompare(right.name))) {
    const absolutePath = path.join(directory, entry.name)
    const relativePath = relativePrefix
      ? path.posix.join(relativePrefix, entry.name)
      : entry.name

    if (entry.isDirectory()) {
      files.push(...await collectAssetFiles(absolutePath, relativePath))
      continue
    }

    if (!entry.isFile()) {
      continue
    }

    if (relativePath.endsWith('.map')) {
      continue
    }

    files.push(relativePath)
  }

  return files
}

const inputDir = path.resolve(rootDir, getArgValue('--input') ?? 'dist')
const outFile = path.resolve(
  rootDir,
  getArgValue('--out') ??
    path.join('build', 'native-host', 'generated', 'embedded_reaper_react.cpp'),
)

const assetFiles = await collectAssetFiles(inputDir)
const indexAssetPath = 'index.html'

if (!assetFiles.includes(indexAssetPath)) {
  throw new Error(`Embedded frontend build is missing ${indexAssetPath}: ${inputDir}`)
}

const assetRecords = []

for (const relativePath of assetFiles) {
  const absolutePath = path.join(inputDir, relativePath)
  const fileBuffer = await readFile(absolutePath)
  const symbolName = sanitizeSymbolName(relativePath)

  assetRecords.push({
    byteCount: fileBuffer.length,
    contentType: getMimeType(relativePath),
    cppArrayName: `kEmbeddedAssetBytes_${symbolName}`,
    cppRecordName: `kEmbeddedAssetRecord_${symbolName}`,
    formattedBytes: formatByteArray(fileBuffer),
    relativePath,
    webPath: `/${toPosixPath(relativePath)}`,
  })
}

const indexAsset = assetRecords.find((asset) => asset.relativePath === indexAssetPath)

const cppSource = `#include "embedded_reaper_react.h"

#include <cstring>

namespace {

constexpr const char* kEmbeddedReaperReactUrl = "reasounds://app";

${assetRecords
  .map(
    (asset) => `const unsigned char ${asset.cppArrayName}[] = {
${asset.formattedBytes}
};

const EmbeddedReaSoundsAsset ${asset.cppRecordName} = {
  "${asset.webPath}",
  "${asset.contentType}",
  ${asset.cppArrayName},
  ${asset.byteCount}
};`,
  )
  .join('\n\n')}

const EmbeddedReaSoundsAsset* const kEmbeddedReaSoundsAssets[] = {
${assetRecords.map((asset) => `  &${asset.cppRecordName}`).join(',\n')}
};

constexpr std::size_t kEmbeddedReaSoundsAssetCount =
  sizeof(kEmbeddedReaSoundsAssets) / sizeof(kEmbeddedReaSoundsAssets[0]);

} // namespace

const char* GetEmbeddedReaperReactUrl()
{
  return kEmbeddedReaperReactUrl;
}

bool IsEmbeddedReaperReactUrl(const std::string& url)
{
  return url.empty() || url == kEmbeddedReaperReactUrl;
}

const std::string& GetEmbeddedReaperReactHtml()
{
  static const std::string html(
    reinterpret_cast<const char*>(${indexAsset.cppArrayName}),
    ${indexAsset.byteCount});
  return html;
}

const EmbeddedReaSoundsAsset* GetEmbeddedReaSoundsAsset(const char* path)
{
  if (!path || !path[0]) {
    return nullptr;
  }

  for (std::size_t index = 0; index < kEmbeddedReaSoundsAssetCount; ++index) {
    const EmbeddedReaSoundsAsset* asset = kEmbeddedReaSoundsAssets[index];
    if (asset && std::strcmp(asset->path, path) == 0) {
      return asset;
    }
  }

  return nullptr;
}

const EmbeddedReaSoundsAsset* GetEmbeddedReaSoundsAsset(const std::string& path)
{
  return GetEmbeddedReaSoundsAsset(path.c_str());
}

const EmbeddedReaSoundsAsset* GetEmbeddedReaSoundsIndexAsset()
{
  return &${indexAsset.cppRecordName};
}

std::size_t GetEmbeddedReaSoundsAssetCount()
{
  return kEmbeddedReaSoundsAssetCount;
}
`

await mkdir(path.dirname(outFile), { recursive: true })
await writeFile(outFile, cppSource, 'utf8')

console.log('Generated embedded ReaSounds asset bundle:')
console.log(`  Out    : ${outFile}`)
console.log(`  Input  : ${inputDir}`)
console.log(`  Assets : ${assetRecords.length}`)
console.log(`  Index  : /${indexAssetPath}`)
