# KiCad 10 + mcp-server-kicad (MCP tools for schematic/PCB/DRC/exports) + Java 25 for Freerouting.
FROM kicad/kicad:10.0.8-full
USER root
RUN apt-get update \
 && apt-get install -y --no-install-recommends python3-venv python3-pip curl ca-certificates \
 && rm -rf /var/lib/apt/lists/*
# Eclipse Temurin JRE 25 (Freerouting 2.5 needs Java 25+)
RUN curl -fsSL "https://api.adoptium.net/v3/binary/latest/25/ga/linux/x64/jre/hotspot/normal/eclipse" -o /tmp/jre.tgz \
 && mkdir -p /opt/jre && tar -xzf /tmp/jre.tgz -C /opt/jre --strip-components=1 && rm /tmp/jre.tgz
ENV PATH=/opt/jre/bin:$PATH
# --system-site-packages: the server's fill_zones/autoroute tools import KiCad's pcbnew module.
RUN python3 -m venv --system-site-packages /opt/mcp \
 && /opt/mcp/bin/pip install --no-cache-dir mcp-server-kicad==0.21.1
ENV PATH=/opt/mcp/bin:$PATH
USER kicad
WORKDIR /work
