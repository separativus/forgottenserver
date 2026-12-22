FROM hydra.registry.com/mirror/docker.io/library/debian:13.8-slim@sha256:faa19aad47c2bab02ff384beff2e98af8a452d6a089015a639b502e123d48979
RUN apt-get update && apt-get install -y --no-install-recommends \
      cmake build-essential git ca-certificates \
      libluajit-5.1-dev libmariadb-dev libmariadb-dev-compat \
      libboost-system-dev libboost-iostreams-dev libboost-locale-dev \
      libpugixml-dev libssl-dev libfmt-dev libboost-test-dev \
 && rm -rf /var/lib/apt/lists/*
