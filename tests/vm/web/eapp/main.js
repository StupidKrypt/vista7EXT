// A plain Electron program: one window with the page given on the command line, sandboxed as by default.
const { app, BrowserWindow } = require('electron');
app.setPath('userData', process.argv.find(a => a.startsWith('--data=')).slice(7));
app.commandLine.appendSwitch('autoplay-policy', 'no-user-gesture-required');
app.whenReady().then(() => {
  const w = new BrowserWindow({ width: 1200, height: 740, webPreferences: { sandbox: true, contextIsolation: true } });
  w.loadURL(process.argv.find(a => a.startsWith('http')));
  for (const e of ['render-process-gone', 'unresponsive', 'did-fail-load']) w.webContents.on(e, (...a) => console.log(e, JSON.stringify(a.slice(1))));
  app.on('child-process-gone', (e, d) => console.log('child-process-gone', JSON.stringify(d)));
});
app.on('window-all-closed', () => app.quit());
