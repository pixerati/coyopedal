import { defineConfig } from 'vite'
import type { Plugin } from 'vite'
import react from '@vitejs/plugin-react'

// The built page's Content-Security-Policy. Only on build: the dev server
// injects an inline script for React refresh.
const CSP = [
  "default-src 'self'",
  "script-src 'self' 'wasm-unsafe-eval'",
  "style-src 'self' 'unsafe-inline'",
  "img-src 'self' data: https:",
  "media-src 'self' blob:",
  "connect-src 'self'",
  "worker-src 'self' blob:",
].join('; ')

const csp = (): Plugin => ({
  name: 'csp',
  apply: 'build',
  transformIndexHtml: (html) =>
    html.replace(
      '<head>',
      `<head>\n    <meta http-equiv="Content-Security-Policy" content="${CSP}" />`,
    ),
})

// base './' so the built page loads from file:// inside Electron.
export default defineConfig({
  base: './',
  plugins: [react(), csp()],
  build: { outDir: 'dist', target: 'chrome130', sourcemap: true },
  server: { port: 5173, strictPort: true },
})
