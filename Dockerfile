# The bridge with its web page, the watch app and the Android app. Built by ./build.sh
FROM golang:1.27-trixie AS build
WORKDIR /src
COPY bridge/go.mod bridge/go.sum ./
RUN go mod download
COPY bridge/ ./
RUN CGO_ENABLED=1 go build -trimpath -tags "goolm sqlite_fts5" -ldflags "-s -w" -o /bridge .

FROM debian:trixie-slim
LABEL org.opencontainers.image.source=https://github.com/gymnae/wristrix org.opencontainers.image.licenses=AGPL-3.0-only
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates && rm -rf /var/lib/apt/lists/* \
	&& useradd --uid 10001 --no-create-home --home-dir /app bridge && install -d -o bridge -g bridge -m 700 /app/data
COPY --from=build /bridge /app/bridge
COPY dist/wristrix.pbw dist/wristrix.apk /app/downloads/
COPY LICENSE /app/
WORKDIR /app
USER 10001
VOLUME /app/data
EXPOSE 8080
HEALTHCHECK --interval=30s --start-period=20s CMD ["/app/bridge", "healthcheck"]
CMD ["/app/bridge"]
