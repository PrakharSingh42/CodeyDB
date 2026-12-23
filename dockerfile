FROM ubuntu:22.04 AS build
RUN apt-get update && apt-get install -y --no-install-recommends cmake g++ make
WORKDIR /src
COPY . .
RUN cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j && ctest --test-dir build --output-on-failure

FROM ubuntu:22.04
ARG TTYD_VERSION=1.7.3
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates wget \
    && arch="$(uname -m)" \
    && wget -q -O /usr/local/bin/ttyd "https://github.com/tsl0922/ttyd/releases/download/${TTYD_VERSION}/ttyd.${arch}" \
    && chmod +x /usr/local/bin/ttyd \
    && useradd --create-home codey \
    && mkdir /data && chown codey /data
COPY --from=build /src/build/codeydb /usr/local/bin/codeydb
USER codey
VOLUME /data
EXPOSE 7681
# A web terminal is only started with a password you choose:
#   docker run -p 7681:7681 -e TTYD_CREDENTIAL=name:password -v codey:/data codeydb
# One client at a time, because one process may open the database.
CMD ["sh", "-c", "exec ttyd -p 7681 -m 1 -c \"${TTYD_CREDENTIAL:?set TTYD_CREDENTIAL=name:password}\" codeydb --data /data"]
