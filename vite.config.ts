import path from "node:path"
import { defineConfig } from "vite"
import { sveltekit } from "@sveltejs/kit/vite"

const shimRoot = path.resolve("src/shims")

export default defineConfig({
    base: "./",
    clearScreen: false,
    plugins: [sveltekit()],
    resolve: {
        alias: {
            "@tauri-apps/api/path": path.join(shimRoot, "tauri-path.ts"),
            "@tauri-apps/api/webview": path.join(shimRoot, "tauri-webview.ts"),
            "@tauri-apps/plugin-dialog": path.join(
                shimRoot,
                "tauri-plugin-dialog.ts"
            ),
            "@tauri-apps/plugin-fs": path.join(shimRoot, "tauri-plugin-fs.ts"),
            "@tauri-apps/plugin-http": path.join(
                shimRoot,
                "tauri-plugin-http.ts"
            ),
            "@tauri-apps/plugin-opener": path.join(
                shimRoot,
                "tauri-plugin-opener.ts"
            ),
            "@crabnebula/tauri-plugin-drag": path.join(
                shimRoot,
                "tauri-plugin-drag.ts"
            ),
        },
    },
    server: {
        port: 1337,
        strictPort: true,
    },
})
