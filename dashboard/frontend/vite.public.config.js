import { defineConfig } from 'vite'
import { fileURLToPath, URL } from 'node:url'

export default defineConfig({
  build: {
    outDir: 'dist-public',
    rollupOptions: { input: fileURLToPath(new URL('./public.html', import.meta.url)) }
  }
})
