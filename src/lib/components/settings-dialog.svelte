<script lang="ts">
    import { isAbsolute } from "@tauri-apps/api/path"
    import * as Dialog from "$lib/components/ui/dialog"
    import Settings from "lucide-svelte/icons/settings"
    import { buttonVariants } from "$lib/components/ui/button/index.js"
    import { cn } from "$lib/utils"
    import ExternalLink from "$lib/components/external-link.svelte"
    import Input from "$lib/components/ui/input/input.svelte"
    import Button from "$lib/components/ui/button/button.svelte"
    import FolderOpen from "lucide-svelte/icons/folder-open"
    import TriangleAlert from "lucide-svelte/icons/triangle-alert"
    import Undo2 from "lucide-svelte/icons/undo-2"
    import Label from "$lib/components/ui/label/label.svelte"
    import {
        config,
        isSamplesDirValid,
        saveConfig,
        settingsDialog,
        updateTheme,
    } from "$lib/shared/config.svelte"
    import Slider from "$lib/components/ui/slider/slider.svelte"
    import { open as openDialog } from "@tauri-apps/plugin-dialog"
    import ThemeSelect from "./theme-select.svelte"
    import KeySelect from "$lib/components/key-select.svelte"
    import Switch from "$lib/components/ui/switch/switch.svelte"
    import * as Select from "$lib/components/ui/select/index"

    let flashbangAudio = $state<HTMLAudioElement>(null!)
    let samplesDirDraft = $state(config.samples_dir ?? "")
    let samplesDirDraftValid = $state<boolean | null>(null)

    const downloadModeOptions = [
        {
            description: "Save the rendered WAV exactly as previewed.",
            label: "Basic",
            value: "basic",
        },
        {
            description:
                "For loops, adapt the rendered WAV to the current project BPM and key before save/drag.",
            label: "Fit Loops To Track",
            value: "fit_loops",
        },
    ] as const

    const downloadModeLabel = $derived(
        downloadModeOptions.find(
            (option) => option.value === config.download_mode,
        )?.label ?? "Basic",
    )

    const loopFitKeyModeOptions = [
        {
            description:
                "Transpose only when the project key is detected confidently. Never asks.",
            label: "Auto",
            value: "auto",
        },
        {
            description:
                "Ask once per project when the key cannot be detected. The prompt can be skipped.",
            label: "Ask when unsure",
            value: "ask",
        },
        {
            description: "Always transpose to the key chosen below.",
            label: "Fixed project key",
            value: "fixed",
        },
        {
            description: "Never transpose. Match the project tempo only.",
            label: "Tempo only",
            value: "off",
        },
    ] as const

    const loopFitKeyModeLabel = $derived(
        loopFitKeyModeOptions.find(
            (option) => option.value === config.loop_fit_key_mode,
        )?.label ?? "Auto",
    )

    const showSamplesDirWarning = $derived(
        samplesDirDraftValid == null
            ? !isSamplesDirValid()
            : !samplesDirDraftValid,
    )

    $effect(() => {
        if (settingsDialog.open) {
            return
        }

        samplesDirDraft = config.samples_dir ?? ""
        samplesDirDraftValid = null
    })

    async function validateSamplesDirDraft() {
        const nextSamplesDir = samplesDirDraft.trim()

        if (!nextSamplesDir) {
            samplesDirDraftValid = false
            return
        }

        samplesDirDraftValid = await isAbsolute(nextSamplesDir)
    }

    async function commitSamplesDirDraft() {
        const nextSamplesDir = samplesDirDraft.trim()
        const normalizedSamplesDir = nextSamplesDir || null

        if (config.samples_dir === normalizedSamplesDir) {
            samplesDirDraft = config.samples_dir ?? ""
            samplesDirDraftValid = null
            return
        }

        config.samples_dir = normalizedSamplesDir
        await saveConfig()
        samplesDirDraft = config.samples_dir ?? ""
        samplesDirDraftValid = null
    }
</script>

<Dialog.Root bind:open={settingsDialog.open}>
    <Dialog.Trigger
        class={cn(
            buttonVariants({ variant: "outline", size: "icon" }),
            "text-muted-foreground flex-shrink-0"
        )}><Settings /></Dialog.Trigger
    >
    <Dialog.Content>
        <Dialog.Header>
            <Dialog.Title>Settings</Dialog.Title>
        </Dialog.Header>
        <div class="flex flex-col gap-4 py-4">
            <div class="flex flex-col gap-2">
                <Label for="fileInput">Samples Directory</Label>
                <p class="text-muted-foreground text-sm">
                    This is where Splicerr will place the Packs & Samples you
                    download.
                </p>
                <div class="flex gap-2">
                    <Input
                        type="text"
                        class={showSamplesDirWarning
                            ? "border-warn focus-visible:border-warn focus-visible:outline-warn"
                            : ""}
                        placeholder="e.g. .../REAPER Media/Splicerr"
                        bind:value={samplesDirDraft}
                        oninput={() => {
                            void validateSamplesDirDraft()
                        }}
                        onchange={() => {
                            void commitSamplesDirDraft()
                        }}
                        onkeydown={(event) => {
                            if (event.key === "Enter") {
                                event.preventDefault()
                                void commitSamplesDirDraft()
                            }

                            if (event.key === "Escape") {
                                event.preventDefault()
                                samplesDirDraft = config.samples_dir ?? ""
                                samplesDirDraftValid = null
                            }
                        }}
                    />
                    <Button
                        class="flex-shrink-0 text-accent-foreground"
                        size="icon"
                        variant="outline"
                        onclick={() => {
                            openDialog({
                                multiple: false,
                                directory: true,
                            }).then((path) => {
                                if (path) {
                                    config.samples_dir = path
                                    samplesDirDraft = path
                                    samplesDirDraftValid = null
                                    saveConfig()
                                }
                            })
                        }}><FolderOpen /></Button
                    >
                </div>
                <div
                    class={cn(
                        "flex gap-2 items-center text-warn text-sm",
                        !showSamplesDirWarning && "opacity-0"
                    )}
                >
                    <TriangleAlert size="16" />
                    Enter a valid absolute directory path.
                </div>
            </div>
            <div class="flex flex-col gap-2">
                <Label for="downloadMode">Download Mode</Label>
                <p class="text-muted-foreground text-sm">
                    Choose whether loops are saved as-is or pre-fitted to the current project before drag/import.
                </p>
                <Select.Root
                    type="single"
                    value={config.download_mode}
                    onValueChange={(value) => {
                        config.download_mode = value as typeof config.download_mode
                        saveConfig()
                    }}
                >
                    <Select.Trigger id="downloadMode" class="w-full justify-between">
                        {downloadModeLabel}
                    </Select.Trigger>
                    <Select.Content>
                        <Select.Group>
                            {#each downloadModeOptions as option}
                                <Select.Item
                                    value={option.value}
                                    label={option.label}
                                >
                                    <div class="flex flex-col">
                                        <span>{option.label}</span>
                                        <span class="text-xs text-muted-foreground">
                                            {option.description}
                                        </span>
                                    </div>
                                </Select.Item>
                            {/each}
                        </Select.Group>
                    </Select.Content>
                </Select.Root>
            </div>
            {#if config.download_mode === "fit_loops"}
                <div class="flex flex-col gap-2">
                    <Label for="loopFitKeyMode">Loop Fit: Key Matching</Label>
                    <p class="text-muted-foreground text-sm">
                        Loop tempo is always matched to the project. This only
                        controls whether Splicerr also transposes the loop.
                    </p>
                    <Select.Root
                        type="single"
                        value={config.loop_fit_key_mode}
                        onValueChange={(value) => {
                            config.loop_fit_key_mode =
                                value as typeof config.loop_fit_key_mode
                            saveConfig()
                        }}
                    >
                        <Select.Trigger
                            id="loopFitKeyMode"
                            class="w-full justify-between"
                        >
                            {loopFitKeyModeLabel}
                        </Select.Trigger>
                        <Select.Content>
                            <Select.Group>
                                {#each loopFitKeyModeOptions as option}
                                    <Select.Item
                                        value={option.value}
                                        label={option.label}
                                    >
                                        <div class="flex flex-col">
                                            <span>{option.label}</span>
                                            <span
                                                class="text-xs text-muted-foreground"
                                            >
                                                {option.description}
                                            </span>
                                        </div>
                                    </Select.Item>
                                {/each}
                            </Select.Group>
                        </Select.Content>
                    </Select.Root>
                    {#if config.loop_fit_key_mode === "fixed"}
                        <div class="flex items-center gap-2">
                            <KeySelect
                                bind:key={config.loop_fit_key}
                                bind:chord_type={config.loop_fit_chord_type}
                                onselect={saveConfig}
                            />
                            <span class="text-muted-foreground text-sm">
                                {config.loop_fit_key
                                    ? "Loops are transposed to this key."
                                    : "Choose a key, otherwise tempo only."}
                            </span>
                        </div>
                    {/if}
                </div>
            {/if}
            <div class="flex flex-col gap-2">
                <Label for="themeSelect">Theme</Label>
                <div class="flex gap-2">
                    <ThemeSelect
                        bind:value={config.ui_theme}
                        onselect={() => {
                            if (config.ui_theme == "light")
                                flashbangAudio.play()
                            updateTheme()
                            saveConfig()
                        }}
                    />
                    <audio
                        bind:this={flashbangAudio}
                        src="/flashbang.mp3"
                        preload="auto"
                    ></audio>
                </div>
            </div>
            <div class="flex flex-col gap-2">
                <Label for="uiScaleSlider">UI Scale</Label>
                <div class="flex gap-4">
                    <Slider
                        id="uiScaleSlider"
                        min={0.5}
                        max={2}
                        step={0.1}
                        type="single"
                        bind:value={config.ui_scale}
                        onValueCommit={saveConfig}
                    />
                    <Button
                        class="flex-shrink-0 text-accent-foreground"
                        size="icon"
                        variant="outline"
                        onclick={() => {
                            config.ui_scale = 1
                            saveConfig()
                        }}
                    >
                        <Undo2 />
                    </Button>
                </div>
            </div>
            <div class="flex flex-col gap-2">
                <Label for="mp3DelayToggle">MP3 Delay Correction</Label>
                <p class="text-muted-foreground text-sm">
                    Cut 12ms from the start of MP3 files to correct for encoder delay.
                </p>
                <div class="flex items-center gap-2">
                    <Switch
                        id="mp3DelayToggle"
                        bind:checked={config.cut_mp3_delay}
                        onchange={() => {
                            saveConfig()
                        }}
                    />
                    <Label for="mp3DelayToggle" class="cursor-pointer">
                        {config.cut_mp3_delay ? "Enabled" : "Disabled"}
                    </Label>
                </div>
            </div>
            <div class="flex flex-col gap-2">
                <Label for="repeatAudioToggle">Repeat Audio</Label>
                <p class="text-muted-foreground text-sm">
                    When enabled, audio will repeat after finishing.
                </p>
                <div class="flex items-center gap-2">
                    <Switch
                        id="repeatAudioToggle"
                        bind:checked={config.repeat_audio}
                        onchange={() => {
                            saveConfig()
                        }}
                    />
                    <Label for="repeatAudioToggle" class="cursor-pointer">
                        {config.repeat_audio ? "Enabled" : "Disabled"}
                    </Label>
                </div>
            </div>
        </div>
        <Dialog.Footer>
            <div
                class="text-muted-foreground inline-flex items-center text-nowrap"
            >
                Built with&nbsp;
                <ExternalLink to="https://svelte.dev" class="shrink-0"
                    ><img
                        class="size-6 align-middle"
                        src="/svelte.svg"
                        alt="Svelte"
                    /></ExternalLink
                >
                &nbsp;+&nbsp;REAPER WebView
                &nbsp;&&nbsp;
                <ExternalLink
                    to="https://www.youtube.com/watch?v=dQw4w9WgXcQ"
                    class="text-2xl align-middle">❤️</ExternalLink
                >
                &nbsp;by&nbsp;
                <ExternalLink
                    to="https://github.com/Robert-K"
                    class="text-primary">Robert-K,</ExternalLink
                >
                &nbsp;inspired by&nbsp;
                <ExternalLink
                    to="https://github.com/ascpixi"
                    class="text-primary">ascpixi</ExternalLink
                >
            </div>
        </Dialog.Footer>
    </Dialog.Content>
</Dialog.Root>
