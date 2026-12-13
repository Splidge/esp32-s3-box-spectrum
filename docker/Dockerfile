# ESP-IDF at the exact commit ESP-SDR pins for the ESP32-S3
# (third_party/esp-sdr/firmware-targets.json). ESP-SDR hooks private PHY
# symbols, so a different IDF revision may link but misbehave.
FROM ubuntu:24.04

RUN apt-get update && apt-get install -y --no-install-recommends \
      ca-certificates git wget flex bison gperf cmake ninja-build ccache \
      libffi-dev libssl-dev python3 python3-venv python3-pip libusb-1.0-0 \
      build-essential xz-utils \
 && rm -rf /var/lib/apt/lists/*

ARG IDF_COMMIT=25fe69f946311abdaf9ad56591f25fedbc20ac98
ENV IDF_PATH=/opt/esp-idf IDF_TOOLS_PATH=/opt/espressif

RUN git init -q $IDF_PATH && cd $IDF_PATH \
 && git remote add origin https://github.com/espressif/esp-idf.git \
 && git fetch -q --depth 1 origin $IDF_COMMIT \
 && git checkout -q FETCH_HEAD \
 && git submodule update --init --recursive --depth 1 --jobs 8

RUN $IDF_PATH/install.sh esp32s3 && rm -rf $IDF_TOOLS_PATH/dist

RUN git config --system --add safe.directory '*'
WORKDIR /project
ENTRYPOINT ["/bin/bash", "-c", ". $IDF_PATH/export.sh >/dev/null && exec \"$@\"", "--"]
CMD ["idf.py", "build"]
