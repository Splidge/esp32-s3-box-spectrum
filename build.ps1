# Builds the firmware in the pinned ESP-IDF container. Extra arguments go to idf.py.
param([Parameter(ValueFromRemainingArguments)][string[]]$IdfArgs = @('build'))
docker image inspect esp-sdr-idf:25fe69f *> $null
if ($LASTEXITCODE) { docker build -t esp-sdr-idf:25fe69f "$PSScriptRoot/docker" }
docker run --rm -v "${PSScriptRoot}:/project" esp-sdr-idf:25fe69f idf.py @IdfArgs
exit $LASTEXITCODE
