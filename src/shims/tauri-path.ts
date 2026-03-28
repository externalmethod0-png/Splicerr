import {
    getAppCacheDirectory,
    getAppConfigDirectory,
    isAbsolutePath,
    joinWindowsPath,
} from "./native-bridge"

export function sep() {
    return "\\"
}

export async function join(...parts: string[]) {
    return joinWindowsPath(...parts)
}

export async function appCacheDir() {
    return await getAppCacheDirectory()
}

export async function appConfigDir() {
    return await getAppConfigDirectory()
}

export async function isAbsolute(path: string) {
    return isAbsolutePath(path)
}
