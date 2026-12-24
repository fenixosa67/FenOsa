# Headless FenOsa; compose.yaml is an example. fenosactl is the control program of github.com/throneproj/Throne-api (GPL-3.0)
# under the name FenOsa ships it with; its THRONE_* variables belong to that program.
#
# The build context holds the bundled Linux builds as linux-amd64/ and linux-arm64/ (one is enough for a single platform):
#   - CI: each FenOsa-<tag>-linux-<arch>.zip unzipped, its FenOsa/ dir renamed to linux-<arch>/;
#   - locally: deployment/ after a build (Dockerfile.dockerignore sends only those dirs, without FenOsa.debug).
# FENOSACTL_REF is the throneproj/Throne-api commit fenosactl is built from; CI passes build.yml's FENOSACTL_REF.
#   docker build -f docker/Dockerfile --build-arg FENOSACTL_REF=<commit> -t fenosa deployment
#   docker buildx build --platform linux/amd64,linux/arm64 -f docker/Dockerfile --build-arg FENOSACTL_REF=<commit> <context>

# build.yml passes its GO_VERSION; this default is for local builds.
ARG GO_VERSION=1.27.5

FROM --platform=$BUILDPLATFORM golang:${GO_VERSION} AS fenosactl
ARG FENOSACTL_REF
ARG TARGETOS
ARG TARGETARCH
WORKDIR /src
RUN set -e; \
    if [ -z "$FENOSACTL_REF" ]; then echo "pass --build-arg FENOSACTL_REF=<Throne-api commit>" >&2; exit 1; fi; \
    git init -q .; \
    git fetch -q --depth=1 https://github.com/throneproj/Throne-api "$FENOSACTL_REF" \
        || { echo "Throne-api $FENOSACTL_REF is not on GitHub" >&2; exit 1; }; \
    git checkout -q FETCH_HEAD
RUN CGO_ENABLED=0 GOOS=$TARGETOS GOARCH=$TARGETARCH go build -trimpath -o /out/fenosactl ./cmd/thronectl

FROM ubuntu:24.04
ARG TARGETARCH
ARG DEBIAN_FRONTEND=noninteractive
LABEL org.opencontainers.image.title="FenOsa" \
      org.opencontainers.image.description="FenOsa proxy manager, headless; managed with fenosactl" \
      org.opencontainers.image.licenses="GPL-3.0-or-later"
# --headless runs the desktop binary, so the libraries Qt's GUI modules link must load even though no window ever opens.
# No libssl: the bundled Qt's TLS plugin links OpenSSL statically, and FenOsaCore and fenosactl bring their own TLS.
# No machine-id in the image: each container then generates its own HWID into the data dir instead of every pull sharing one.
RUN apt-get update \
 && apt-get install -y --no-install-recommends \
        ca-certificates tini \
        libegl1 libgl1 libopengl0 libglx0 libfontconfig1 libfreetype6 libxkbcommon0 libx11-6 libx11-xcb1 libxcb1 \
        libdbus-1-3 libglib2.0-0t64 \
 && rm -rf /var/lib/apt/lists/* /etc/machine-id /var/lib/dbus/machine-id \
 && install -d -m 0700 /var/lib/fenosa
COPY linux-${TARGETARCH}/ /opt/FenOsa/
COPY --from=fenosactl /out/fenosactl /usr/local/bin/fenosactl
# A missing library fails the build here rather than in the first container's dynamic loader.
RUN missing=$(ldd /opt/FenOsa/FenOsa /opt/FenOsa/FenOsaCore 2>&1 | grep -F 'not found'); \
    if [ -n "$missing" ]; then echo "$missing" >&2; exit 1; fi
# With THRONE_WEB_LISTEN set, fenosactl web runs beside FenOsa in this container, so it shares FenOsa's network and
# restarts with it; it starts once --print-connection finds the API, and again whenever it exits.
RUN printf '%s\n' '#!/bin/sh' \
        'if [ -n "${THRONE_WEB_LISTEN:-}" ]; then' \
        '    (' \
        '        while :; do' \
        '            if conn=$(/opt/FenOsa/FenOsa --print-connection 2>/dev/null); then' \
        '                (eval "$conn" && exec fenosactl web)' \
        '            fi' \
        '            sleep 3' \
        '        done' \
        '    ) &' \
        'fi' \
        'exec /opt/FenOsa/FenOsa --headless "$@"' >/usr/local/bin/fenosa-entrypoint \
 && chmod 0755 /usr/local/bin/fenosa-entrypoint

# Change the data dir with FENOSA_DATA_DIR, not --data-dir: the health check finds the instance through it.
ENV FENOSA_DATA_DIR=/var/lib/fenosa \
    FENOSA_RESTART_MODE=exit \
    THRONE_WEB_STATE_DIR=/var/lib/fenosa/web \
    HOME=/var/lib/fenosa
VOLUME /var/lib/fenosa
# --health exits 0 healthy, 1 unhealthy or starting, 2 no instance; Docker counts any non-zero as a failed probe.
HEALTHCHECK --interval=30s --timeout=10s --start-period=60s CMD ["/opt/FenOsa/FenOsa", "--health"]
STOPSIGNAL SIGTERM
# tini without -g: SIGTERM reaches FenOsa alone (the entrypoint execs it), which then stops the core and the kill switch
# in order.
ENTRYPOINT ["/usr/bin/tini", "--", "/usr/local/bin/fenosa-entrypoint"]
