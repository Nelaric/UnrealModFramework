// Copyright (c) 2026 Nelaric Contributors
// Send a single encrypted response immediately, including while other runners queue.
const { dirname } = require('node:path')

async function upload() {
  const { DefaultArtifactClient } = await import('@actions/artifact')
  const [name, file] = process.argv.slice(2)
  const client = new DefaultArtifactClient()
  await client.uploadArtifact(name, [file], dirname(file), { retentionDays: 1 })
}

upload().catch(() => {
  console.error('Could not publish the encrypted SDK response.')
  process.exitCode = 1
})
