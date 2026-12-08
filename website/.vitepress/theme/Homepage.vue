<script setup>
import { onMounted, ref } from 'vue'
import { withBase } from 'vitepress'
import landscape from '../assets/landscape.png'

const channels = { RGB: null, R: '1 0 0', G: '0 1 0', B: '0 0 1' }
const channel = ref('RGB')
const ready = ref(false)
onMounted(() => { ready.value = true })
const guide = withBase('/docs/adopting.html')
</script>

<template>
  <div class="screen-home">
    <section class="opening" aria-labelledby="headline">
      <div class="pitch">
        <h1 id="headline">Pixels in.<br><em>SIXEL out.</em></h1>
        <p>Give your renderer a terminal output. Pass an RGB24 framebuffer to sixel-screen and read keyboard, mouse and resize events through its C API.</p>
        <div class="home-actions">
          <a class="start-link" :href="withBase('/start.html')">Run the example <span aria-hidden="true">→</span></a>
          <a class="text-link" :href="guide">Integration guide</a>
        </div>
      </div>
      <figure class="frame-lab">
        <figcaption><span class="frame-name">Framebuffer inspector</span><span>384 × 240</span></figcaption>
        <svg class="filter-defs" width="0" height="0" aria-hidden="true" focusable="false">
          <defs>
            <template v-for="(row, key) in channels" :key="key">
              <filter v-if="row" :id="'plane-' + key" color-interpolation-filters="sRGB">
                <feColorMatrix type="matrix" :values="(row + ' 0 0 ').repeat(3) + '0 0 0 1 0'" />
              </filter>
            </template>
          </defs>
        </svg>
        <img :src="landscape" width="384" height="240" alt="An orange sun setting behind ridges drawn in bands of green pixels."
          :style="{ filter: channel === 'RGB' ? undefined : 'url(#plane-' + channel + ')' }" />
        <div class="lab-controls">
          <span>Channels</span>
          <div role="group" aria-label="Display colour channels">
            <button v-for="(_, key) in channels" :key="key" type="button" :disabled="!ready" :aria-pressed="channel === key"
              :aria-label="({ RGB: 'Full colour', R: 'Red channel', G: 'Green channel', B: 'Blue channel' })[key]"
              @click="channel = key">{{ key }}</button>
          </div>
          <a :href="withBase('/examples/landscape.c')" download aria-label="Download landscape.c, the source of the preview">landscape.c ↗</a>
        </div>
      </figure>
    </section>
    <section class="integration" aria-labelledby="integrate">
      <div>
        <h2 id="integrate">Bring your own pixels.</h2>
        <p>Keep drawing into memory. Once a frame is ready, describe its dimensions and row stride. The session negotiates ordinary SIXEL or the extensions the receiver advertises.</p>
        <a class="text-link" :href="withBase('/example.html')">Read the C example <span aria-hidden="true">→</span></a>
      </div>
      <div class="code-sample">
        <span>Inside your render loop</span>
        <pre><code><b>sixel_screen_frame</b> frame = {
    .pixels = pixels,
    .width = width, .height = height,
    .stride = bytes_per_row,
    .length = buffer_size
};
result = <b>sixel_screen_present</b>(session, &amp;frame);</code></pre>
      </div>
    </section>
    <nav class="reference-list" aria-label="Developer resources">
      <a :href="withBase('/docs/api.html')"><strong>C API reference</strong><span>Frame layout, events and session lifetime</span><i aria-hidden="true">↗</i></a>
      <a :href="withBase('/tests/INTEROPERABILITY.html')"><strong>Receiver interoperability</strong><span>Replay fixtures and results from XTerm and sixel-desktop</span><i aria-hidden="true">↗</i></a>
      <a :href="withBase('/llms.txt')" target="_self"><strong>llms.txt</strong><span>Plain-text guides and source files for coding agents</span><i aria-hidden="true">↗</i></a>
    </nav>
  </div>
</template>
