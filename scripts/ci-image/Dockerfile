# The one environment for every Linux CI job: here, on mac-studio, or on a
# hosted runner (blorp/CI_PLAN.md, C1). Built per platform (linux/arm64,
# linux/amd64) on whichever Docker daemon runs the job. The pinned Linux seeds
# in blorp/bootstrap.env were linked in this image, so a rebuild that changes
# its clang can change what a seed link produces.
FROM ubuntu:26.04
ENV DEBIAN_FRONTEND=noninteractive LC_ALL=C.UTF-8
# clang and GCC are the two C compilers the lanes test, and libclang-rt-dev
# holds clang's sanitizer runtimes, which the test driver links. python3 runs
# blorp/scripts/allocation-sites for its e2e suite; gdb is for a failed run's
# backtrace. Nothing a job runs needs the network.
RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        binutils clang gcc gdb libc6-dev libclang-rt-dev make python3 \
    && rm -rf /var/lib/apt/lists/*
RUN useradd --create-home ci
USER ci
WORKDIR /home/ci
