FROM ubuntu:22.04

# Install dependencies
RUN apt-get update && apt-get install -y \
    build-essential \
    cmake \
    g++ \
    wget \
    curl

# Install ttyd (web terminal)
RUN wget -O /usr/local/bin/ttyd https://github.com/tsl0922/ttyd/releases/download/1.7.3/ttyd.x86_64
RUN chmod +x /usr/local/bin/ttyd

# Copy your database
WORKDIR /app
COPY . .

# Build
RUN mkdir build && cd build && cmake .. && make

# Expose web terminal
EXPOSE 7681

# Run database in web terminal
CMD ["ttyd", "-p", "7681", "-c", "admin:demo123", "/app/build/prakhardb"]