import { appConfigDir, isAbsolute } from "@tauri-apps/api/path"
import {
    exists,
    BaseDirectory,
    readTextFile,
    create,
    writeTextFile,
    mkdir,
    stat,
} from "@tauri-apps/plugin-fs"
import { resetMode, setMode } from "mode-watcher"
import {
    getDefaultSamplesDirectory,
    getSavedProjectMediaDirectory,
} from "../../shims/native-bridge"

const CONFIG_FILE_NAME = "config.json"

export type UITheme = "system" | "light" | "dark"
export type DownloadMode = "basic" | "fit_loops"
export type SamplesDirMode = "default" | "project" | "custom"

const DEFAULT_CONFIG = {
    samples_dir: null as string | null,
    samples_dir_mode: "default" as SamplesDirMode,
    samples_dir_custom: null as string | null,
    ui_theme: "system" as UITheme,
    ui_scale: 1,
    cut_mp3_delay: true,
    repeat_audio: true,
    download_mode: "basic" as DownloadMode,
    skip_downloaded_samples: true,
}

let samplesDirValid = $state(false)

export const settingsDialog = $state({ open: false })

export const isSamplesDirValid = () => samplesDirValid

export const config = $state<typeof DEFAULT_CONFIG>(
    JSON.parse(JSON.stringify(DEFAULT_CONFIG)),
)

async function resolveDefaultSamplesDir() {
    return getDefaultSamplesDirectory()
}

async function resolveProjectSamplesDir() {
    return (await getSavedProjectMediaDirectory()) ?? (await resolveDefaultSamplesDir())
}

export async function validateSamplesDir() {
    async function validate() {
        const currentPath = await getEffectiveSamplesDir()
        if (!currentPath) return false
        if (!(await isAbsolute(currentPath))) return false

        try {
            if (!(await exists(currentPath))) {
                return true
            }
            if (!(await stat(currentPath)).isDirectory) return false
        } catch {
            return true // Might not exist yet
        }
        return true
    }

    samplesDirValid = await validate()

    console.log(
        samplesDirValid
            ? "Samples Directory valid"
            : "Samples Directory invalid",
    )

    return samplesDirValid
}

export async function getEffectiveSamplesDir(): Promise<string> {
    switch (config.samples_dir_mode) {
        case "project":
            return await resolveProjectSamplesDir()
        case "custom":
            return config.samples_dir_custom || await resolveDefaultSamplesDir()
        case "default":
        default:
            return await resolveDefaultSamplesDir()
    }
}

export async function loadConfig() {
    if (
        !(await exists(CONFIG_FILE_NAME, { baseDir: BaseDirectory.AppConfig }))
    ) {
        config.samples_dir_mode = "default"
        console.log("Config not found, using default mode")
    } else {
        const fileContent = await readTextFile(CONFIG_FILE_NAME, {
            baseDir: BaseDirectory.AppConfig,
        })
        const loaded = JSON.parse(fileContent)

        // Migration for old config
        if (loaded.samples_dir && !loaded.samples_dir_custom && !loaded.samples_dir_mode) {
            loaded.samples_dir_custom = loaded.samples_dir
            loaded.samples_dir_mode = "custom"
        }

        Object.assign(config, loaded)
        console.log("Config loaded")
    }

    // Initialize effective path for the session
    config.samples_dir = await getEffectiveSamplesDir()
    await validateSamplesDir()
}

export async function saveConfig() {
    config.samples_dir = await getEffectiveSamplesDir()
    await validateSamplesDir()

    const appConfig = await appConfigDir()
    if (!(await exists(appConfig))) await mkdir(appConfig)

    if (
        !(await exists(CONFIG_FILE_NAME, { baseDir: BaseDirectory.AppConfig }))
    ) {
        await create(CONFIG_FILE_NAME, { baseDir: BaseDirectory.AppConfig })
    }

    await writeTextFile(CONFIG_FILE_NAME, JSON.stringify(config), {
        baseDir: BaseDirectory.AppConfig,
    })
    console.log("Config saved")
}

export function updateTheme() {
    switch (config.ui_theme) {
        case "system":
            resetMode()
            break
        default:
            setMode(config.ui_theme)
            break
    }
}
