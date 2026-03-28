import {
    fileExists,
    fileMkdir,
    fileReadBinary,
    fileReadText,
    fileStat,
    fileWriteBinary,
    fileWriteText,
    getAppConfigDirectory,
    joinWindowsPath,
} from "./native-bridge"

export const BaseDirectory = {
    AppConfig: "AppConfig",
} as const

function resolvePath(
    path: string,
    options?: { baseDir?: (typeof BaseDirectory)[keyof typeof BaseDirectory] },
) {
    if (options?.baseDir === BaseDirectory.AppConfig) {
        return getAppConfigDirectory().then((basePath) =>
            joinWindowsPath(basePath, path),
        )
    }

    return Promise.resolve(path)
}

export async function exists(
    path: string,
    options?: { baseDir?: (typeof BaseDirectory)[keyof typeof BaseDirectory] },
) {
    return await fileExists(await resolvePath(path, options))
}

export async function mkdir(path: string) {
    return await fileMkdir(path)
}

export async function readFile(path: string) {
    return await fileReadBinary(path)
}

export async function readTextFile(
    path: string,
    options?: { baseDir?: (typeof BaseDirectory)[keyof typeof BaseDirectory] },
) {
    return await fileReadText(await resolvePath(path, options))
}

export async function writeTextFile(
    path: string,
    text: string,
    options?: { baseDir?: (typeof BaseDirectory)[keyof typeof BaseDirectory] },
) {
    return await fileWriteText(await resolvePath(path, options), text)
}

export async function stat(path: string) {
    return await fileStat(path)
}

export async function create(
    path: string,
    options?: { baseDir?: (typeof BaseDirectory)[keyof typeof BaseDirectory] },
) {
    const resolvedPath = await resolvePath(path, options)
    let buffer = new Uint8Array()

    return {
        async close() {
            return true
        },
        async write(data: Uint8Array) {
            buffer = data
            await fileWriteBinary(resolvedPath, buffer)
            return true
        },
    }
}
