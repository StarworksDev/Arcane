#! arcsyntax-test grammar="Svelte" marker="@>"
<script lang="ts">
@> <- entity.name.tag.svelte
@>^^^^^ entity.name.tag.svelte
@>      ^^^^ entity.other.attribute-name.svelte
@>          ^ punctuation.separator.key-value.svelte
@>           ^^^^ string.quoted.double.svelte
@>               ^ entity.name.tag.svelte
  import type { Snippet } from "svelte";
@>^^^^^^ keyword.control.import.ts
@>              ^^^^^^^ entity.name.type.ts
@>                             ^^^^^^^^ string.quoted.double.ts
  let { variant = "ghost", count = 0 }: { variant?: string; count: number } = $props();
@>^^^ storage.type.ts
@>                ^^^^^^^ string.quoted.double.ts
@>                                 ^ constant.numeric.ts
@>                                                  ^^^^^^ support.type.primitive.ts
@>                                                                 ^^^^^^ support.type.primitive.ts
@>                                                                             ^^^^^ entity.name.function.ts
  const items: string[] = []; // `</p>` is not the end
@>^^^^^ storage.type.ts
@>                            ^^^^^^^^^^^^^^^^^^^^^^^^ comment.line.double-slash.ts
</script>
@> <- entity.name.tag.svelte
@>^^^^^^^ entity.name.tag.svelte
<script context="module">
@> <- entity.name.tag.svelte
@>^^^^^ entity.name.tag.svelte
@>      ^^^^^^^ entity.other.attribute-name.svelte
  export const prerender = true; let s = "open
@>^^^^^^ keyword.control.import.js
@>       ^^^^^ storage.type.js
@>                         ^^^^ constant.language.js
@>                                       ^^^^^ string.quoted.double.js
</script>
@> <- entity.name.tag.svelte
@>^^^^^^^ entity.name.tag.svelte
<!-- the card -->
@> <- comment.block.svelte
@>^^^^^^^^^^^^^^^ comment.block.svelte
<button {...rest} class="btn {variant}" type="button" {disabled} on:click={() => count++}>
@> <- punctuation.definition.tag.svelte
@>^^^^^ entity.name.tag.svelte
@>      ^ punctuation.section.embedded.svelte
@>       ^^^ meta.embedded.expression.svelte
@>          ^^^^ meta.embedded.expression.svelte
@>              ^ punctuation.section.embedded.svelte
@>                ^^^^^ entity.other.attribute-name.svelte
@>                      ^^^^ string.quoted.double.svelte
@>                           ^ punctuation.section.embedded.svelte
@>                            ^^^^^^^ meta.embedded.expression.svelte
@>                                   ^ punctuation.section.embedded.svelte
@>                                    ^ string.quoted.double.svelte
@>                                      ^^^^ entity.other.attribute-name.svelte
@>                                           ^^^^^^^^ string.quoted.double.svelte
@>                                                     ^^^^^^^^ meta.embedded.expression.svelte
@>                                                               ^^ keyword.other.directive.svelte
@>                                                                 ^ keyword.other.directive.svelte
@>                                                                  ^^^^^ entity.other.attribute-name.svelte
@>                                                                       ^ punctuation.separator.key-value.svelte
@>                                                                            ^^ keyword.operator.ts
@>                                                                                    ^^ keyword.operator.ts
@>                                                                                       ^ punctuation.definition.tag.svelte
  {@render children()} Count: {count * 2} &amp; more
@>^^^^^^^^ keyword.control.svelte
@>         ^^^^^^^^ entity.name.function.ts
@>                   ^ keyword.control.svelte
@>                     ^^^^^^ none
@>                            ^ punctuation.section.embedded.svelte
@>                             ^^^^^ meta.embedded.expression.svelte
@>                                   ^ keyword.operator.ts
@>                                     ^ constant.numeric.ts
@>                                      ^ punctuation.section.embedded.svelte
@>                                        ^^^^^ constant.character.entity.svelte
@>                                              ^^^^ none
</button>
@> <- punctuation.definition.tag.svelte
@>^^^^^^ entity.name.tag.svelte
{#if items.length > 0 && !hidden}
@> <- keyword.control.svelte
@>^^ keyword.control.svelte
@>   ^^^^^ meta.embedded.expression.svelte
@>                ^ keyword.operator.ts
@>                  ^ constant.numeric.ts
@>                    ^^ keyword.operator.ts
@>                              ^ keyword.control.svelte
  {#each items as item, i (item)}<Card {item} bind:value={item.name} class:active={i === 0} />{/each}
@>^^^^^^ keyword.control.svelte
@>             ^^ keyword.operator.expression.ts
@>                                ^^^^ entity.name.type.svelte
@>                                            ^^^^ keyword.other.directive.svelte
@>                                                 ^^^^^ entity.other.attribute-name.svelte
@>                                                                   ^^^^^ keyword.other.directive.svelte
@>                                                                         ^^^^^^ entity.other.attribute-name.svelte
@>                                                                                   ^^^ keyword.operator.ts
@>                                                                                          ^^ punctuation.definition.tag.svelte
@>                                                                                            ^^^^^^^ keyword.control.svelte
{:else if loading}
@> <- keyword.control.svelte
@>^^^^^^^ keyword.control.svelte
@>        ^^^^^^^ meta.embedded.expression.svelte
{:else}
@> <- keyword.control.svelte
@>^^^^^ keyword.control.svelte
  <p>Nothing: if, else, for</p>
@> ^ entity.name.tag.svelte
@>   ^^^^^^^^^^^^^^^^^^^^^^ none
{/if}
@> <- keyword.control.svelte
@>^^^ keyword.control.svelte
{#await load() then data}{@html data.body}{:catch err}{err.message}{/await}
@> <- keyword.control.svelte
@>^^^^^ keyword.control.svelte
@>      ^^^^ entity.name.function.ts
@>                       ^^^^^^ keyword.control.svelte
@>                                        ^^^^^^^ keyword.control.svelte
@>                                                                 ^^^^^^^^ keyword.control.svelte
<style>
@> <- entity.name.tag.svelte
@>^^^^ entity.name.tag.svelte
  .btn { color: #fff; padding: 7px 16px; }
@>^^^^ entity.other.attribute-name.class.css
@>       ^^^^^ support.type.property-name.css
@>              ^^^^ constant.other.color.css
@>                             ^^^ constant.numeric.css
</style>
@> <- entity.name.tag.svelte
@>^^^^^^ entity.name.tag.svelte
