<script lang="ts">
    import * as Dialog from "$lib/components/ui/dialog"
    import Button from "$lib/components/ui/button/button.svelte"
    import Label from "$lib/components/ui/label/label.svelte"
    import KeySelect from "$lib/components/key-select.svelte"
    import {
        cancelLoopFitKeyPrompt,
        confirmLoopFitKeyPrompt,
        loopFitKeyDialog,
    } from "$lib/shared/loop-fit.svelte"

    $effect(() => {
        if (!loopFitKeyDialog.open && loopFitKeyDialog.resolve) {
            cancelLoopFitKeyPrompt()
        }
    })
</script>

<Dialog.Root bind:open={loopFitKeyDialog.open}>
    <Dialog.Content class="sm:max-w-[460px]">
        <Dialog.Header>
            <Dialog.Title>Choose Project Key</Dialog.Title>
            <Dialog.Description>
                ReaSounds could not confidently detect the active project key from MIDI notes.
            </Dialog.Description>
        </Dialog.Header>

        <div class="flex flex-col gap-4 py-4">
            <div class="flex flex-col gap-2 text-sm">
                <div>
                    <span class="text-muted-foreground">Detection source:</span>
                    {loopFitKeyDialog.source || "none"}
                </div>
                <div>
                    <span class="text-muted-foreground">Detected key:</span>
                    {loopFitKeyDialog.pendingProjectKey}
                </div>
            </div>

            <div class="flex flex-col gap-2">
                <Label for="loopFitKey">Target key</Label>
                <KeySelect
                    bind:key={loopFitKeyDialog.selectedKey}
                    bind:chord_type={loopFitKeyDialog.selectedChordType}
                    onselect={() => {
                        loopFitKeyDialog.error = ""
                    }}
                />
            </div>

            {#if loopFitKeyDialog.error}
                <p class="text-sm text-destructive">
                    {loopFitKeyDialog.error}
                </p>
            {/if}
        </div>

        <Dialog.Footer class="gap-2">
            <Button variant="outline" onclick={cancelLoopFitKeyPrompt}>
                Cancel
            </Button>
            <Button onclick={confirmLoopFitKeyPrompt}>
                Continue
            </Button>
        </Dialog.Footer>
    </Dialog.Content>
</Dialog.Root>
