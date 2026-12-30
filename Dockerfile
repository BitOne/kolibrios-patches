FROM debian:trixie
RUN apt-get update && apt-get install -y --no-install-recommends \
	gcc-mingw-w64-i686 gcc-multilib fasm mtools make python3 patch && rm -rf /var/lib/apt/lists/*
