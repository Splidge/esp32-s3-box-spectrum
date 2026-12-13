# Runs the interface tests in the build container; images land in build/ui.
New-Item -ItemType Directory -Force "$PSScriptRoot/../build/ui" | Out-Null
docker run --rm --entrypoint bash -v "$(Resolve-Path "$PSScriptRoot/.."):/project" esp-sdr-idf:25fe69f -c 'gcc -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover -Itests/stub -Imain tests/view_test.c main/view.c main/ui.c -lm -o /tmp/t && /tmp/t build/ui'
