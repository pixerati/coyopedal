// The only bridge between the page and the main process.
const { contextBridge, ipcRenderer } = require('electron')

contextBridge.exposeInMainWorld('desktop', {
  isElectron: true,
  platform: process.platform,
  settings: {
    get: () => ipcRenderer.invoke('settings:get'),
    set: (patch) => ipcRenderer.invoke('settings:set', patch),
  },
  files: {
    save: (name, data, filters) => ipcRenderer.invoke('file:save', { name, data, filters }),
    saveMany: (files) => ipcRenderer.invoke('file:saveMany', { files }),
    open: (filters, multi) => ipcRenderer.invoke('file:open', { filters, multi }),
    scanFolder: () => ipcRenderer.invoke('folder:scan'),
    read: (p) => ipcRenderer.invoke('file:read', p),
  },
  library: {
    index: () => ipcRenderer.invoke('library:index'),
    saveIndex: (index) => ipcRenderer.invoke('library:saveIndex', index),
    put: (key, data) => ipcRenderer.invoke('library:put', { key, data }),
    get: (key) => ipcRenderer.invoke('library:get', key),
    remove: (key) => ipcRenderer.invoke('library:remove', key),
  },
  net: {
    fetch: (url, opts = {}) => ipcRenderer.invoke('net:fetch', { url, ...opts }),
  },
  tone3000: {
    signIn: () => ipcRenderer.invoke('tone3000:signIn'),
    signOut: () => ipcRenderer.invoke('tone3000:signOut'),
  },
  openExternal: (url) => ipcRenderer.invoke('open:external', url),
  onSerialChanged: (fn) => ipcRenderer.on('serial:changed', fn),
})
