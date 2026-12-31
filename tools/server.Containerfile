# The image of a server, made from the Linux package. deploy.yml builds and starts it, and
# docs/admin.md explains how.
FROM docker.io/library/debian:trixie-slim

# So that old ones can be found and removed.
LABEL ersatsz-server=""

# Unpacks it.
ADD ersatsz-linux-x86_64.tar.gz /opt/

# For the files that the game downloads, beside the world. The folder comes from outside.
ENV XDG_CACHE_HOME=/data/cache

EXPOSE 24642/udp
ENTRYPOINT ["/opt/ersatsz-linux-x86_64/ersatsz", "--serve", "24642", "--keep", "/data", "--log", "-"]
