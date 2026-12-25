# Builds in one image, runs in a smaller one
ARG VERSION=22
FROM node:${VERSION} AS build
WORKDIR /app
COPY package.json ./
RUN npm ci \
    # between the lines of a command
    && npm run build

FROM nginx:alpine
ENV GREETING="Hello from $HOSTNAME"
COPY --from=build /app/dist /usr/share/nginx/html
EXPOSE 80
CMD ["nginx", "-g", "daemon off;"]
