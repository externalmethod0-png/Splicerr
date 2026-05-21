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
        getEffectiveSamplesDir,
    } from "$lib/shared/config.svelte"
    import Slider from "$lib/components/ui/slider/slider.svelte"
    import { open as openDialog } from "@tauri-apps/plugin-dialog"
    import ThemeSelect from "./theme-select.svelte"
    import Switch from "$lib/components/ui/switch/switch.svelte"
    import * as Select from "$lib/components/ui/select/index"

    let flashbangAudio = $state<HTMLAudioElement>(null!)
    let samplesDirDraft = $state(config.samples_dir_custom ?? "")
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

    const samplesDirModeOptions = [
        {
            description: "Use Splicerr's default library folder.",
            label: "Default",
            value: "default",
        },
        {
            description: "Use the current project's Media/Splicerr folder; unsaved projects fall back to Default.",
            label: "Project Media",
            value: "project",
        },
        {
            description: "Choose a custom permanent folder.",
            label: "Custom Path",
            value: "custom",
        },
    ] as const

    const downloadModeLabel = $derived(
        downloadModeOptions.find(
            (option) => option.value === config.download_mode,
        )?.label ?? "Basic",
    )

    const samplesDirModeLabel = $derived(
        samplesDirModeOptions.find(
            (option) => option.value === config.samples_dir_mode,
        )?.label ?? "Default",
    )

    const showSamplesDirWarning = $derived(
        config.samples_dir_mode === "custom" && (samplesDirDraftValid == null
            ? !isSamplesDirValid()
            : !samplesDirDraftValid),
    )

    $effect(() => {
        if (settingsDialog.open) {
            return
        }

        samplesDirDraft = config.samples_dir_custom ?? ""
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

        if (config.samples_dir_custom === normalizedSamplesDir) {
            samplesDirDraft = config.samples_dir_custom ?? ""
            samplesDirDraftValid = null
            return
        }

        config.samples_dir_custom = normalizedSamplesDir
        await saveConfig()
        samplesDirDraft = config.samples_dir_custom ?? ""
        samplesDirDraftValid = null
    }

    async function onSamplesDirModeChange(value: string) {
        config.samples_dir_mode = value as typeof config.samples_dir_mode
        config.samples_dir = await getEffectiveSamplesDir()
        await saveConfig()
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
        <div class="flex flex-col gap-4 py-4 max-h-[80vh] overflow-y-auto px-1">
            <div class="flex flex-col gap-2">
                <Label for="samplesDirMode">Download Location</Label>
                <p class="text-muted-foreground text-sm">
                    Choose where Splicerr will save WAVs. Samples are kept in one folder with metadata in the filename.
                </p>
                <Select.Root
                    type="single"
                    value={config.samples_dir_mode}
                    onValueChange={onSamplesDirModeChange}
                >
                    <Select.Trigger id="samplesDirMode" class="w-full justify-between">
                        {samplesDirModeLabel}
                    </Select.Trigger>
                    <Select.Content>
                        <Select.Group>
                            {#each samplesDirModeOptions as option}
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
                {#if config.samples_dir}
                    <p class="text-muted-foreground text-xs break-all">
                        Current path: {config.samples_dir}
                    </p>
                {/if}
            </div>

            {#if config.samples_dir_mode === "custom"}
            <div class="flex flex-col gap-2">
                <Label for="fileInput">Custom Samples Directory</Label>
                <div class="flex gap-2">
                    <Input
                        type="text"
                        class={showSamplesDirWarning
                            ? "border-warn focus-visible:border-warn focus-visible:outline-warn"
                            : ""}
                        placeholder="e.g. D:\Samples\Splicerr"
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
                                samplesDirDraft = config.samples_dir_custom ?? ""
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
                                    config.samples_dir_custom = path
                                    samplesDirDraft = path
                                    samplesDirDraftValid = null
                                    saveConfig()
                                }
                            })
                        }}><FolderOpen /></Button
                    >
                </div>
                {#if showSamplesDirWarning}
                <div
                    class={cn(
                        "flex gap-2 items-center text-warn text-sm"
                    )}
                >
                    <TriangleAlert size="16" />
                    Enter a valid absolute directory path.
                </div>
                {/if}
            </div>
            {/if}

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
                    class="text-primary">love</ExternalLink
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
