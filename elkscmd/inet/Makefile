BASEDIR=..

include $(BASEDIR)/Makefile-rules

###############################################################################

LOCALFLAGS=-I$(ELKSCMD_DIR)

###############################################################################

PRGS = arp curl ftp ftpd httpd ifconfig netcat netstat nslookup ping tcpdump telnet telnetd traceroute urlget
PRGS += tinyirc/tinyirc

all: $(PRGS)

install: $(PRGS)
	$(INSTALL) $(PRGS) $(DESTDIR)/bin
	$(INSTALL) -d $(DESTDIR)/var/www
	$(INSTALL) sample_index.html $(DESTDIR)/var/www/index.html
#	$(INSTALL) resolv.cfg $(DESTDIR)/etc

arp: arp.o $(TINYPRINTF)
	$(LD) $(LDFLAGS) -o $@ $^ $(LDLIBS)

ftp: ftp.o $(TINYPRINTF)
	$(LD) $(LDFLAGS) -maout-stack=6144 -maout-heap=4096 -o $@ $^ $(LDLIBS)

ftpd: ftpd.o $(TINYPRINTF)
	$(LD) $(LDFLAGS) -maout-stack=4096 -maout-heap=4096 -o $@ $^ $(LDLIBS)

httpd: httpd.o $(TINYPRINTF)
	$(LD) $(LDFLAGS) -maout-heap=256 -maout-stack=2048 -o $@ $^ $(LDLIBS)

netcat: netcat.o $(TINYPRINTF)
	$(LD) $(LDFLAGS) -maout-heap=2048 -maout-stack=1024 -o $@ $^ $(LDLIBS)

netstat: netstat.o $(TINYPRINTF)
	$(LD) $(LDFLAGS) -o $@ $^ $(LDLIBS)

nslookup: nslookup.o $(TINYPRINTF)
	$(LD) $(LDFLAGS) -o $@ $^ $(LDLIBS)

ping: ping.o $(TINYPRINTF)
	$(LD) $(LDFLAGS) -o $@ $^ $(LDLIBS)

ifconfig: ifconfig.o $(TINYPRINTF)
	$(LD) $(LDFLAGS) -o $@ $^ $(LDLIBS)

tcpdump: tcpdump.o $(TINYPRINTF)
	$(LD) $(LDFLAGS) -o $@ $^ $(LDLIBS)

traceroute: traceroute.o $(TINYPRINTF)
	$(LD) $(LDFLAGS) -o $@ $^ $(LDLIBS)

telnet: telnet.o $(TINYPRINTF)
	$(LD) $(LDFLAGS) -o $@ $^ $(LDLIBS)

telnetd: telnetd.o telopt.o
	$(LD) $(LDFLAGS) -maout-heap=256 -maout-stack=1024 -o $@ $^ $(LDLIBS)

curl: curl.o $(TINYPRINTF)
	$(LD) $(LDFLAGS) -maout-stack=2048 -maout-heap=2048 -o $@ $^ $(LDLIBS)

urlget: urlget.o $(TINYPRINTF)
	$(LD) $(LDFLAGS) -o $@ $^ $(LDLIBS)

tinyirc/tinyirc: tinyirc/tinyirc.o $(TINYPRINTF)
	$(LD) $(LDFLAGS) -maout-heap=8192 -o $@ $^ $(LDLIBS)

clean:
	$(RM) *.o tinyirc/*.o $(PRGS)
