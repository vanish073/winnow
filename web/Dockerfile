# The dashboard as a static build behind nginx, which forwards /v1 and /healthz to the ingest
# service (make demo; docs/RELEASE.md section 4). The demo snapshot is mounted at /demo at run time.
FROM node:24-bookworm-slim AS build
WORKDIR /src
COPY package.json package-lock.json ./
RUN npm ci --no-audit --no-fund
COPY . .
RUN rm -rf public/demo && npx ng build

FROM nginx:1.29-alpine
COPY nginx.conf /etc/nginx/conf.d/default.conf
COPY --from=build /src/dist/winnow-web/browser /usr/share/nginx/html
EXPOSE 8080
