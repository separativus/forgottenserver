FROM hydra.registry.com/mirror/docker.io/library/debian:12.15-slim@sha256:e67eeead736ff7bbe258ef088bff683635c561b1fcfefad0806c1df4ab49ce0e
RUN apt-get update && apt-get install -y --no-install-recommends \
      cmake build-essential git ca-certificates \
      libluajit-5.1-dev libmariadb-dev libmariadb-dev-compat \
      libboost-system-dev libboost-iostreams-dev libboost-locale-dev \
      libpugixml-dev libssl-dev libfmt-dev libboost-test-dev \
 && rm -rf /var/lib/apt/lists/*
