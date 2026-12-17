# The ingest service and winnowctl (docs/RELEASE.md). Build from the repo root:
#   docker build -f ingest/Dockerfile -t winnow-ingest ingest
FROM golang:1.27.4-bookworm AS build
WORKDIR /src
COPY go.mod go.sum ./
RUN go mod download
COPY . .
RUN CGO_ENABLED=0 go build -trimpath -ldflags="-s -w" -o /out/ingest ./cmd/ingest \
 && CGO_ENABLED=0 go build -trimpath -ldflags="-s -w" -o /out/winnowctl ./cmd/winnowctl

# distroless: CA certificates (Neon needs TLS), no shell, runs as a non-root user.
FROM gcr.io/distroless/static-debian12:nonroot
COPY --from=build /out/ingest /out/winnowctl /usr/local/bin/
ENV WINNOW_INGEST_ADDR=:8080
EXPOSE 8080
USER nonroot
ENTRYPOINT ["/usr/local/bin/ingest"]
