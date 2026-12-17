// Copyright (c) 2026 Nelaric Contributors
// A JavaScript action receives the Actions artifact runtime credentials. Keep the
// private release credential in the trusted Python process, away from the uploader.
const { spawnSync } = require('node:child_process')
const { join } = require('node:path')

const server = spawnSync('python', ['-u', 'Scripts/CI/sdk_access.py'], {
  stdio: 'inherit',
  env: { ...process.env, UPLOADER: join(__dirname, 'upload.js'), NODE: process.execPath }
})
process.exitCode = server.status ?? 1
