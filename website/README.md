# Build the sixel-screen website

Use Node.js 22.12 or later. From this directory:

```sh
npm ci
npm run dev
```

Run `BASE_PATH=/sixel-screen/ npm run build` and `BASE_PATH=/sixel-screen/ npm run preview` to check a production build at the project URL. GitHub Pages serves the contents of `.vitepress/dist/`.

The site includes the repository's adoption guide, API index, receiver report and C example directly. The root `llms.txt` links to plain-text copies of the same files. Keep website tooling here so native release archives can continue shipping the offline documents in `../docs/`.

To refresh the inspector image after editing its C source, run these commands from this directory:

```sh
cc -std=c99 public/examples/landscape.c -lm -o /tmp/sixel-landscape
/tmp/sixel-landscape | ffmpeg -y -i pipe:0 -frames:v 1 -pix_fmt rgb24 .vitepress/assets/landscape.png
```
