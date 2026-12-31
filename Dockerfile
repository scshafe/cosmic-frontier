# The deployed stack's image, and images for trying the game without the
# lobby and for testing. Debian trixie, pinned by digest; the binaries run as
# nobody (65534).
#   docker build -t cosmic-frontier .                   # the stack (default, last stage):
#                                                       # netplay-kit's lobby and cf_gameserver
#   docker build --target bot -t cosmic-frontier-bot .
#   docker build --target server -t cosmic-frontier-server .   # cf_server, one endless match:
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
 && cmake --build build --parallel --target cf_server cf_bot cf_gameserver npk_lobby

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

# The stack's image: netplay-kit's lobby (apps/npk_lobby.cpp, from the pinned commit) and
# cf_gameserver, with the levels and the home page's text. deploy/stack/compose.yaml picks one
# binary per service with `entrypoint`, so the stack has one image and one pin. The last stage, so
# a plain `docker build .` makes it.
FROM debian:trixie-slim@sha256:8aa5a7bf5a1955bddbe7d74fcdd0b91ab30e74362a8b73af672b0481b35b44a0 AS stack
COPY --from=build /src/build/npk_lobby /npk-lobby
COPY --from=build /src/build/cf_gameserver /cf-gameserver
COPY levels /opt/cosmic-frontier/levels
COPY site/site.json /opt/cosmic-frontier/site.json
WORKDIR /opt/cosmic-frontier
USER 65534:65534
EXPOSE 8080/tcp 7777/udp
ENTRYPOINT ["/npk-lobby"]
