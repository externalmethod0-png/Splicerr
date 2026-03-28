// Tauri doesn't have a Node.js server to do proper SSR
// so we will use adapter-static to prerender the app (SSG)
// See: https://v2.tauri.app/start/frontend/sveltekit/ for more info
import adapter from "@sveltejs/adapter-static"
import { vitePreprocess } from "@sveltejs/vite-plugin-svelte"

/** @type {import('@sveltejs/kit').Config} */
const config = {
    preprocess: vitePreprocess(),
    kit: {
        adapter: adapter({
            assets: "dist",
            pages: "dist",
        }),
        alias: {
            $lib: "./src/lib",
            "@tauri-apps/api/path": "./src/shims/tauri-path.ts",
            "@tauri-apps/api/webview": "./src/shims/tauri-webview.ts",
            "@tauri-apps/plugin-dialog": "./src/shims/tauri-plugin-dialog.ts",
            "@tauri-apps/plugin-fs": "./src/shims/tauri-plugin-fs.ts",
            "@tauri-apps/plugin-http": "./src/shims/tauri-plugin-http.ts",
            "@tauri-apps/plugin-opener": "./src/shims/tauri-plugin-opener.ts",
            "@crabnebula/tauri-plugin-drag":
                "./src/shims/tauri-plugin-drag.ts",
        },
    },
}

export default config
