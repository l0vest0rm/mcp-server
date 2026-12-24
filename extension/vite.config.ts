import { defineConfig } from 'vite'; import { resolve } from 'path';
export default defineConfig({build:{emptyOutDir:true,outDir:'dist',rollupOptions:{input:resolve(__dirname,'src/content.ts'),output:{entryFileNames:'content.js',format:'iife',inlineDynamicImports:true}}}});
