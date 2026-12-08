import { defineConfig } from 'vitepress'

const base = process.env.BASE_PATH || '/'
const pages = [
  { text: 'Run the example', link: '/start' },
  { text: 'Integrate the library', link: '/docs/adopting' },
  { text: 'Framebuffer example', link: '/example' },
  { text: 'C API reference', link: '/docs/api' },
  { text: 'Receiver interoperability', link: '/tests/INTEROPERABILITY' },
]

export default defineConfig({
  title: 'sixel-screen',
  description: 'Present a CPU framebuffer on SIXEL and SIXEL+ terminals from C. Build a consumer, submit RGB24 pixels and handle terminal input.',
  base,
  srcExclude: ['vendor/**', 'README.md', 'public/**'],
  vite: { ssr: { noExternal: ['@dyne/vite-theme'] } },
  markdown: {
    config(md) {
      // C sources are downloads. Keep VitePress from treating their URLs as pages.
      const linkOpen = md.renderer.rules.link_open
      md.renderer.rules.link_open = (tokens, index, ...args) => {
        const token = tokens[index]
        if (/\.(c|h)$/.test(token.attrGet('href'))) token.attrSet('download', '')
        return linkOpen(tokens, index, ...args)
      }
    },
  },
  themeConfig: {
    logo: '/dyne-mark.svg',
    nav: [
      { text: 'Get started', link: '/start' },
      { text: 'API', link: '/docs/api' },
      { text: 'llms.txt', link: base + 'llms.txt', target: '_self' },
    ],
    sidebar: [{ text: 'Developer guide', items: pages }],
    socialLinks: [{ icon: 'github', link: 'https://github.com/dyne/sixel-screen' }],
    search: { provider: 'local' },
    footer: { message: 'Designed, written and maintained by Denis Roio.', copyright: 'Copyright © 2026 Dyne.org foundation · MIT License' },
  },
})
