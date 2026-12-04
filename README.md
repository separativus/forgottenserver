forgottenserver [![Build Status](https://github.com/otland/forgottenserver/actions/workflows/build-vcpkg.yml/badge.svg?branch=master)](https://github.com/otland/forgottenserver/actions/workflows/build-vcpkg.yml "vcpkg build status") [![Build Status](https://github.com/otland/forgottenserver/actions/workflows/docker-image.yml/badge.svg?branch=master)](https://github.com/otland/forgottenserver/actions/workflows/docker-image.yml "Docker image build status")
===============

The Forgotten Server is a free and open-source MMORPG server emulator written in C++. It is a fork of the [OpenTibia Server](https://github.com/opentibia/server) project. To connect to the server, you can use [OTClient](https://github.com/mehah/otclient).

### This fork

* `7.60` (default branch) is the 7.60/7.72 engine of the TibiaFun server.
* The game image is built and deployed from separativus/tibiafun-tfs-migration, which pins the `7.60` commit it ships. This repository publishes no image. `.github/workflows/ci-760.yml` builds and tests this branch on self-hosted runners, on push and manual dispatch only, never for pull requests.
* CI pulls its base images as pinned mirror copies, written in the workflow and in `Dockerfiles/builder/Dockerfile` (the CI build image); pull requests of the mirror job raise them.
* Database access: names and defaults in `.envs/mysql.env.sample`. To run the engine from this checkout: `chmod 700 .envs`, then `for f in .envs/*.sample; do [ -e "${f%.sample}" ] || install -m 600 "$f" "${f%.sample}"; done`
* `key.pem` is the well-known OpenTibia RSA key that OT clients carry. It is public on purpose and stays in the repository root. The TibiaFun login keeps this default key; the operator accepts that risk knowingly.
* Repository layout: convention v1, [container-registry/convention/README.md](https://github.com/separativus/container-registry/blob/main/convention/README.md) (private). Open points are tracked privately with the prefix `[ENGINE]` in separativus/tibiafun-tfs-migration.

### Getting Started

* [Compiling](https://github.com/otland/forgottenserver/wiki/Compiling), alternatively download [releases](https://github.com/otland/forgottenserver/releases)
* [Scripting Reference](https://github.com/otland/forgottenserver/wiki/Script-Interface)
* [Contributing](https://github.com/otland/forgottenserver/wiki/Contributing)

### Support

If you need help, please visit the [support forum on OTLand](https://otland.net/forums/support.16/). Our issue tracker is not a support forum, and using it as one will result in your issue being closed. If you were unable to get assistance in the support forum, you should consider [becoming a premium user on OTLand](https://otland.net/account/upgrades) which grants you access to the premium support forum and supports OTLand financially.

### Issues

We use the [issue tracker on GitHub](https://github.com/otland/forgottenserver/issues). Keep in mind that everyone who is watching the repository gets notified by e-mail when there is activity, so be thoughtful and avoid writing comments that aren't meaningful for an issue (e.g. "+1"). If you'd like for an issue to be fixed faster, you should either fix it yourself and submit a pull request, or place a bounty on the issue.
