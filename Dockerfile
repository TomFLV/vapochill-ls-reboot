FROM alpine:3.22 AS build
RUN apk add --no-cache gcc musl-dev linux-headers make
WORKDIR /src
COPY . .
RUN make web LDFLAGS=-static CFLAGS="-O2 -Wall -Wextra -Werror"

FROM scratch
COPY --from=build /src/build/chillweb /chillweb
EXPOSE 8267
ENTRYPOINT ["/chillweb"]
