# The game server image (and a bot image for testing it). Debian trixie, pinned
# by digest; the binaries run as nobody (65534).
#   docker build -t cosmic-frontier-server .            # the server (default)
#   docker build --target bot -t cosmic-frontier-bot .
#   docker run -e CF_MATCH_TOKEN=<token> -p 7777:7777/udp cosmic-frontier-server
# Jolt is built for x86-64 with AVX2 by default: the host needs an AVX2 CPU.
FROM debian:trixie@sha256:3cda3ca472ce45507a5109c6a3907093e24d9ae67d55954c9a07a45665dafba2 AS build
RUN apt-get update \
 && apt-get install -y --no-install-recommends cmake g++ make ca-certificates \
 && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY CMakeLists.txt ./
COPY cmake cmake
COPY include include
COPY src src
COPY server server
COPY tools tools
RUN cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF \
 && cmake --build build --parallel --target cf_server cf_bot

FROM debian:trixie-slim@sha256:8aa5a7bf5a1955bddbe7d74fcdd0b91ab30e74362a8b73af672b0481b35b44a0 AS bot
COPY --from=build /src/build/cf_bot /usr/local/bin/cf_bot
COPY levels /opt/cosmic-frontier/levels
WORKDIR /opt/cosmic-frontier
USER 65534:65534
ENTRYPOINT ["cf_bot"]

FROM debian:trixie-slim@sha256:8aa5a7bf5a1955bddbe7d74fcdd0b91ab30e74362a8b73af672b0481b35b44a0 AS server
COPY --from=build /src/build/cf_server /usr/local/bin/cf_server
COPY levels /opt/cosmic-frontier/levels
WORKDIR /opt/cosmic-frontier
USER 65534:65534
EXPOSE 7777/udp
ENTRYPOINT ["cf_server"]
# Health: GET /healthz on 127.0.0.1:8080 inside the container (deploy/stack/).
CMD ["--port", "7777", "--level", "levels/box.level", "--seats", "8", "--fill", "8", "--health-port", "8080"]
