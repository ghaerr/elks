/* urlget.c Copyright 2000 by Michael Temari All Rights Reserved
 *
 * 04/05/2000 Michael Temari <Michael@TemWare.Com>
 * 09/29/2001 Ported to ELKS(and linux) (Harry Kalogiroy <harkal@rainbow.cs.unipi.gr>)
 * 10/16/2021 Added ftpput, verbose option and improved error handling <helge@skrivervik.com>
 *
 * Implements HTTP POST & GET, FTP GET,PUT and directory listings, TCP GET (typical via 
 * netcat at the other end.
 * 
 * Assumes hard links to the appropriate names - ftpget, ftpput, urlget, tcpget, tcpput.
 * Optons (http only):
 * 	-h -- include header in output stream (httpget)
 * 	-d -- discard data (httpget)
 * 	-p -- post instead of get (httpget), data to post (ascii/UTF) is appended to the URL (after a '?').
 *	-v -- verbose file listing & error reporting, progress meter (ftpput/ftpget)
 * 3/7/2025 Added -U, -F, -P, -H for urlget, ftpget, ftpput, httpget
 */
#include <stdio.h>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <time.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define _PROTOTYPE(a,b) a b
_PROTOTYPE(char *unesc, (char *s));
_PROTOTYPE(void encode64, (char **pp, char *s));
_PROTOTYPE(char *auth, (char *user, char *pass));
_PROTOTYPE(int skipit, (char *buf, int len, int *skip));
_PROTOTYPE(int httpget, (char *host, int port, char *user, char *pass, char *path, int headers, int discard, int post));
_PROTOTYPE(void ftppasv, (char *reply));
_PROTOTYPE(int ftpreply, (FILE *fpr));
_PROTOTYPE(int ftpcmd, (FILE *fpw, FILE *fpr, char *cmd, char *arg));
_PROTOTYPE(int ftpio, (char *host, int port, char *user, char *pass, char *path, int type, int verbose));
_PROTOTYPE(int tcpget, (char *host, int port, char *user, char *pass, char *path));
_PROTOTYPE(int main, (int argc, char *argv[]));

char ftpphost[15+1];
unsigned int ftppport;
int use_stdin = 0;
char *progname;

/* operating modes */
#define	SCHEME_URLGET   1
#define	SCHEME_FTPGET	2
#define	SCHEME_FTPPUT	3
#define	SCHEME_HTTPGET	4

#define TRANS_DEBUG	0	/* for debug dumps */

char buffer[4096];

static int net_connect(char *host, int port)
{
	int netfd, e;
	struct sockaddr_in in_adr;
	struct linger l;

	netfd = socket(AF_INET, SOCK_STREAM, 0);
	if (netfd < 0)
		return -1;

	in_adr.sin_family = AF_INET;
	in_adr.sin_port = PORT_ANY;
	in_adr.sin_addr.s_addr = INADDR_ANY;

	if (bind(netfd, (struct sockaddr *)&in_adr, sizeof(struct sockaddr_in)) < 0)
		goto error;

	l.l_onoff = 1;	/* turn on linger option: will send RST on close*/
	l.l_linger = 0;	/* must be 0 to turn on option*/
	setsockopt(netfd, SOL_SOCKET, SO_LINGER, &l, sizeof(l));

	in_adr.sin_family = AF_INET;
	in_adr.sin_port = htons(port);
	in_adr.sin_addr.s_addr = in_gethostbyname(host);
	if (!in_adr.sin_addr.s_addr)
		goto error;

	if (in_connect(netfd, (struct sockaddr *)&in_adr, sizeof(struct sockaddr_in), 10) < 0)
		goto error;

	return netfd;
error:
	e = errno;
	close(netfd);
	errno = e;
	return -1;
}

/* if errflag set, send TCP RST on close, else send FIN */
static void net_close(int fd, int errflag)
{
	/* Send RST on close was previously turned on by net_connect*/
	if (!errflag) {
		struct linger l;

		l.l_onoff = 0;	/* turn off linger option: will send FIN on close*/
		l.l_linger = 0;
		setsockopt(fd, SOL_SOCKET, SO_LINGER, &l, sizeof(l));
	}
	close(fd);
}

/*
 * urlget  [-hp]  [tcp:|ftp:|http:]//url
 * httpget [-hpd] http://host[:port] path
 * ftpget  [-v]   ftp://host[:port] path[/] [user [pass]]
 * ftpput         ftp://host[:port] remotepath [user [pass]] localpath
 */
int usage(void)
{
    fprintf(stderr,
     "Usage: %s [-UFPHhpdv] [http:|ftp:|tcp://host[:port][url] [path][/] [user [pass]]\n",
     progname);
    return -1;
}

char *unesc(char *s) {
   char *p, *p2;
   unsigned char c;

   p = s;
   p2 = s;
   while (*p) {
   	if (*p != '%') {
   		*p2++ = *p++;
   		continue;
   	}
   	p++;
   	if (*p == '%') {
   		*p2++ = *p++;
   		continue;
   	}
   	if (*p >= '0' && *p <= '9') c = *p++ - '0'; else
   	if (*p >= 'a' && *p <= 'f') c = *p++ - 'a' + 10; else
   	if (*p >= 'A' && *p <= 'F') c = *p++ - 'A' + 10; else
   		break;
   	if (*p >= '0' && *p <= '9') c = c << 4 | (*p++ - '0'); else
   	if (*p >= 'a' && *p <= 'f') c = c << 4 | ((*p++ - 'a') + 10); else
   	if (*p >= 'A' && *p <= 'F') c = c << 4 | ((*p++ - 'A') + 10); else
   		break;
   	*p2++ = c;
   }
   *p2 = '\0';
   return(s);
}

void encode64(pp, s)
char **pp;
char *s;
{
char *p;
char c[3];
int i;
int len;
static char e64[64] = {
	'A','B','C','D','E','F','G','H','I','J','K','L','M',
	'N','O','P','Q','R','S','T','U','V','W','X','Y','Z',
	'a','b','c','d','e','f','g','h','i','j','k','l','m',
	'n','o','p','q','r','s','t','u','v','w','x','y','z',
	'0','1','2','3','4','5','6','7','8','9','+','/' };

   p = *pp;
   len = strlen(s);
   for (i=0; i < len; i += 3) {
   	c[0] = *s++;
   	c[1] = *s++;
   	c[2] = *s++;
   	*p++ = e64[  c[0] >> 2];
   	*p++ = e64[((c[0] << 4) & 0x30) | ((c[1] >> 4) & 0x0f)];
   	*p++ = e64[((c[1] << 2) & 0x3c) | ((c[2] >> 6) & 0x03)];
   	*p++ = e64[  c[2]       & 0x3f];
   }
   if (i == len+1)
   	p[-1] = '=';
   else
   if (i == len+2) {
   	p[-1] = '=';
   	p[-2] = '=';
   }
   *p = '\0';
   *pp = p;
   return;
}

char *auth(user, pass)
char *user;
char *pass;
{
static char a[128];
char up[128];
char *p;

   strcpy(a, "BASIC ");
   p = a + 6;
   sprintf(up, "%s:%s", user, pass);
   encode64(&p, up);

   return(a);
}

/*
 * Find the occurence of 2 CR-LF pairs in a row, which indicates the end
 * of the header, start of content.
 */
int skipit(char *buf, int len, int *skip) {

   static int lf = 0;
   static int crlf = 0;
   char *p = buf;

   while (--len >= 0) {
   	if ((crlf == 0 || crlf == 2) && *p == '\r')
   		crlf++;
   	else
   	if ((crlf == 1 || crlf == 3) && *p == '\n')
   		crlf++;
   	else
   		crlf = 0;
   	if (*p == '\n')
   		lf++;
   	else
   		lf = 0;
   	if (crlf == 4 || lf == 2) {
   		*skip = 0;
   		return(len);
   	}
   	p++;
   }

   return(0);
}

/* Display an error message*/
void errmsg(const char *msg, ...)
{
    va_list args;

    va_start(args, msg);
    fprintf(stderr, "%s: ", progname);
    vfprintf(stderr, msg, args);
    fprintf(stderr, "\n");
    va_end(args);
}

int httpget(char *host, int port, char *user, char *pass, char *path, 
	int headers, int discard, int post) {

   int fd, skip, s, s2;
   int len = 0;
   int first = 1;
   char *a, *qs;

   if (port == 0)
   	port = 80;

   fd = net_connect(host, port);
   if (fd < 0) {
	perror(host);
	return -1;
   }

   if (post) {
   	qs = strrchr(path, '?');
   	if (qs != (char *)NULL) {
   		*qs++ = '\0';
   		len = strlen(qs);
	}
   }

   if (post && len > 0)
	write(fd, "POST ", 5);
   else
	write(fd, "GET ", 4);
   write(fd, path, strlen(path));
   write(fd, " HTTP/1.0\r\n", 11);
   write(fd, "User-Agent: urlget\r\n", 20);
   write(fd, "Connection: Close\r\n", 19);
   if (*user) {
   	write(fd, "Authorization: ", 15);
   	a = auth(user, pass);
   	write(fd, a, strlen(a));
   	write(fd, "\r\n", 2);
   }
   if (post && len > 0) {
   	sprintf(buffer, "Content-Length: %u\r\n", len);
   	write(fd, buffer, strlen(buffer));
   }
   write(fd, "Host: ", 6);
   write(fd, host, strlen(host));
   write(fd, "\r\n", 2);
   write(fd, "\r\n", 2);
   if (post && len > 0)
   	write(fd, qs, len);

   skip = 1;
   while ((s = read(fd, buffer, sizeof(buffer))) > 0) {
   	if (first && !headers && s > 9 && buffer[9] != '2') {	/* "HTTP/1.x 2xx" */
		errmsg("%s: HTTP error %.3s", path, &buffer[9]);
		net_close(fd, 1);
		return 1;
   	}
   	first = 0;
   	if (skip) {
   		s2 = skipit(buffer, s, &skip);
   		if (headers)
   			write(1, buffer, s - s2);
   	} else
   		s2 = s;
   	if (s2 && !discard)
		if (write(1, &buffer[s - s2], s2) != s2) {
			perror("write");
			return(-1);
		}
   }

   net_close(fd, 0);	/* send FIN on close */

   return 0;
}

void ftppasv(char *reply) {
char *p;
unsigned char n[6];
int i;

   ftppport = 0;

   p = reply;
   while (*p && *p != '(') p++;
   if (!*p) return;
   p++;
   i = 0;
   while (1) {
   	n[i++] = atoi(p);
   	if (i == 6) break;
   	p = strchr(p, ',');
   	if (p == (char *)NULL) return;
   	p++;
   }
   sprintf(ftpphost, "%d.%d.%d.%d", n[0], n[1], n[2], n[3]);
   ftppport = n[4] * 256 + n[5];
   return;
}

int ftpreply(FILE *fpr) {
static char reply[256];
int s;
char code[4];
int ft;

   do {
   	ft = 1;
   	do {
   		if (fgets(reply, sizeof(reply), fpr) == (char *)NULL)
   			return(-1);
   		if (ft) {
   			ft = 0;
   			strncpy(code, reply, 3);
   			code[3] = '\0';
   		}
   	} while (strncmp(reply, code, 3) || reply[3] == '-');
   	s = atoi(code);
   } while (s < 200 && s != 125 && s != 150);
   if (s == 227) {
     ftppasv(reply);
     return 227;
   }
   return s;
}

int ftpcmd( FILE *fpw, FILE *fpr, char *cmd, char *arg)
{
   int s = 0;
   fprintf(fpw, "%s%s%s\r\n", cmd, *arg ? " " : "", arg);
   fflush(fpw);
   s=ftpreply(fpr); 
   return s;
}

int ftpio(char *host, int port, char *user, char *pass, char *path, int type, int verbose) {
   int fd;
   int fd2;
   FILE *fpr;
   FILE *fpw;
   int s;
   int s2 = 0;
   char *p;
   char *p2;
   char typec[2], *list;
   int infile = -1;

   if (port == 0)
   	port = 21;

   if (type == '\0')
   	type = 'i';

   if (type == 'S') {	/* ftpput */
	if (!use_stdin && (infile = open(path, O_RDONLY)) < 0) {
		perror(path);
		return(-1);
	}
	if (use_stdin) infile = 0;
	type = 'i';
   }
   fd = net_connect(host, port);
   if (fd < 0) {
	perror(host);
	return -1;
   }
   fpr = fdopen(fd, "r");
   fpw = fdopen(fd, "w");

   s = ftpreply(fpr);	/* Get server ID message, should be 220 status. */
   if (s / 100 != 2) {
	errmsg("Connect error: %d", s);
	goto error;
   }
   s = ftpcmd(fpw, fpr, "USER", *user ? user : "ftp");
   if (s / 100 == 3)
   	s = ftpcmd(fpw, fpr, "PASS", *pass ? pass : "urlget@x.com");

   if (s / 100 != 2) {
	errmsg("Authentication failed: %d\n", s);
	goto error;
   }

   p = path;
   if (*p == '/') p++;
   while ((p2 = strchr(p, '/')) != (char *)NULL) {
   	*p2++ = '\0';
   	s = ftpcmd(fpw, fpr, "CWD", unesc(p));
	if ((s/100) != 2) {		/* 250 = success */
		if (infile >= 0) {		/* ftpput: Try to create the directory */
   			s = ftpcmd(fpw, fpr, "MKD", unesc(p));
			if ((s/100) != 2) {	/* 257 = success */
				errmsg("Create directory %s failed, error %d", p, s);
				goto error;
			} 
			if (verbose) errmsg("Destination directory created: %s", p);
   			s = ftpcmd(fpw, fpr, "CWD", unesc(p)); /* assume success */

		} else {
			errmsg("Remote change directory failed: %s -- status %d", p, s);
			goto error;	/* assume this is fatal */
		}
	}
   	p = p2;
   }

   sprintf(typec, "%c", type == 'd' ? 'A' : type);
   s = ftpcmd(fpw, fpr, "TYPE", typec);
   if (s / 100 != 2) {
	errmsg("Type error: %d", s);
	goto error;
   }
   if (strlen(p) == 0) type = 'd'; 	/* last char is '/', it's a directory, list files */
   ftppport=0; 				/* to check if retrieved below */

   s = ftpcmd(fpw, fpr, "PASV", "");
 
   if (ftppport==0) {			/* set in ftpcmd */
	errmsg("Error listing directory: %d", s);
	goto error; 
   }
   fd2 = net_connect(ftpphost, ftppport);
   if (fd2 < 0) {	
	perror(ftpphost);
	goto error;
   }
   if (verbose) 
	list = "LIST"; 
   else 
	list = "NLST";
   if (infile < 0) { 		/* ftpget */
	s = ftpcmd(fpw, fpr, type == 'd' ? list : "RETR", unesc(p));
   	if ((s/100) != 1) {
		errmsg("Cannot open remote file: %d", s);
		goto error;
   	}
	while ((s = read(fd2, buffer, sizeof(buffer))) > 0) {
		if (verbose) fprintf(stderr, ".");
   		s2 = write(1, buffer, s);
   		if (s2 != s) { s = -1; break; }	/* ERROR */
	}
	if (verbose) fprintf(stderr, ".\n");
	if (s < 0) {
		errmsg("File write error");
		if (s2 == -1)
			perror("");
		else
			fprintf(stderr,".\n");
		net_close(fd2, 1);	/* send RST on close */
		/* should delete destination file: stdout */
		s = -1;
		goto error;
	}
	s = ftpreply(fpr);	/* get 'Transfer Complete' message */
	if (verbose)
		errmsg("Exit status %d", s);
	s = 0;

   } else { 		/* ftpput */
	s = ftpcmd(fpw, fpr, "STOR", unesc(p));
   	if (s / 100 != 1) {
		errmsg("Cannot open destination file: %d", s);
		/* 553 is the most common error */
		if (s == 553) errmsg("Permission denied");
		goto error;
   	}

	while ((s2 = read(infile, buffer, sizeof(buffer))) > 0) {
		if (verbose) fprintf(stderr, ".");
		s = write(fd2, buffer, s2);
   		if (s2 != s) { s = -1; break; }
	}
	if (verbose) fprintf(stderr, ".\n");
	if (s < 0) {
		/* The server will RST the data channel on write errors,
		 * no need to do any housekeeping at this end. */
		errmsg("Network write error, transfer aborted");
		s2 = ftpcmd(fpw, fpr, "DELE", unesc(p)); /* delete remote file */
		if (verbose)
			errmsg("Cleaning up - removing %s, status %d", p, s);
	} else
		s = 0;
	close(infile);
   }
   net_close(fd2, s);	/* s == 0? FIN: RST */

error:
   (void) ftpcmd(fpw, fpr, "QUIT", "");

   /* flush buffered output, then close descriptor first so that FIN/RST works*/
   fflush(fpw);
   net_close(fd, s);	/* s == 0? FIN: RST */

   fclose(fpr);		/* associated fd already closed above*/
   fclose(fpw);

   return(s == 0 ? 0 : -1);
}


int tcpget(char *host, int port, char *user, char *pass, char *path) {

   int fd;
   int s;
   int s2;

   if (port == 0) {
	errmsg("No port specified");
	return -1;
   }

   fd = net_connect(host, port);
   if (fd < 0) {
	perror(host);
	return -1;
   }
   if (*path == '/')
   	path++;

   write(fd, path, strlen(path));
   write(fd, "\n", 1);
   while ((s = read(fd, buffer, sizeof(buffer))) > 0) {
   	s2 = write(1, buffer, s);
	if (s2 != s) {
	    net_close(fd, 1); /* send RST*/
	    return -1;
	}
   }
   net_close(fd, 0);	/* send FIN*/
   return 0;
}

int main(int argc, char **argv) {

   char *url, scheme;
   char user[64], pass[64], host[64];
   int port, s;
   int type = 'i';	/* default ftp type */
   char *path, *ps, *p, *at;
   int opt_d = 0, opt_h = 0, opt_p = 0, opt_v = 0;

   if ((progname = strrchr(*argv, '/')))
	progname++;
   else
	progname = *argv;
   argv++;
   argc--;

   scheme = SCHEME_URLGET;
   if (!strcmp(progname, "httpget")) scheme = SCHEME_HTTPGET;
   if (!strcmp(progname, "ftpget")) scheme = SCHEME_FTPGET;
   if (!strcmp(progname, "ftpput")) scheme = SCHEME_FTPPUT;

   while (*argv[0] == '-') {
	switch (argv[0][1]) {
	case 'h':
		opt_h = -1;
		break;
	case 'v':
		opt_v = -1;
		break;
	case 'd':
		opt_d = -1;
		break;
	case 'p':
		opt_p = -1;
		break;
	case 'U':
		scheme = SCHEME_URLGET;
		break;
	case 'F':
		scheme = SCHEME_FTPGET;
		break;
	case 'P':
		scheme = SCHEME_FTPPUT;
		break;
	case 'H':
		scheme = SCHEME_HTTPGET;
		break;
	default:
		return usage();
	}
	argv++;
	argc--;
   }

   if (scheme == SCHEME_FTPGET || scheme == SCHEME_FTPPUT) {
	if (argc < 2 || argc > 5)
		return usage();

	/* FIXME: Add the ability to specify input file separately for ftpput */

   	strncpy(host, *argv++, sizeof(host));
	if ((p = strchr(host, ':'))) {
		*p++ = '\0';
		port = atoi(p);
	} else
   		port = 21;
   	path = *argv++;
   	if (argc && (*argv[0] != '-')) {
   		strncpy(user, *argv++, sizeof(user));
   		argc++;
   	} else
   		*user = '\0';
   	if (argc && (*argv[0] != '-')) {
   		strncpy(pass, *argv++, sizeof(pass));
   		argc++;
   	} else
   		*pass = '\0';
	if (scheme == SCHEME_FTPPUT) {
		type = 'S';		/* Always send files as binary, 'S' is the put vs. get flag */
		if (*argv[0] == '-')	/* Allow ftpput to use stdin */
			use_stdin++;
	}
	s = ftpio(host, port, user, pass, path, type, opt_v);
	return(s);
   }
   if (scheme == SCHEME_HTTPGET) {
	if (argc != 2)
		return usage();
   	strncpy(host, *argv++, sizeof(host));
	if ((p = strchr(host, ':'))) {
		*p++ = '\0';
		port = atoi(p);
	} else
   		port = 80;
   	path = *argv++;
	s = httpget(host, port, user, pass, path, opt_h, opt_d, opt_p);
	return(s);
   }

   if (argc != 1)
	return usage();

   url = *argv++;
   argc--;

   if (strncmp(url, "http://", 7) == 0) {
	scheme = SCHEME_HTTPGET;
   	ps = url + 7;
   } else
   if (strncmp(url, "ftp://", 6) == 0) {
	if (scheme != SCHEME_FTPPUT)
		scheme = SCHEME_FTPGET;
   	ps = url + 6;
   } else
   if (strncmp(url, "tcp://", 6) == 0) {
	scheme = SCHEME_URLGET;
   	ps = url + 6;
   } else {
	errmsg("Must specify http://, ftp:// or tcp:// url prefix");
	return(-1);
   }

   user[0] = '\0';
   pass[0] = '\0';
   host[0] = '\0';
   port = 0;

   p = ps;
   while (*p && *p != '/') p++;
   path = p;
   *path = '\0';

   at = strchr(ps, '@');
   if (at != (char *)NULL) {
   	*at = '\0';
   	p = ps;
   	while (*p && *p != ':') p++;
   	if (*p)
   		*p++ = '\0';
	strcpy(user, ps);
   	strcpy(pass, p);
   	ps = at + 1;
   }

   *path = '/';
   p = ps;
   while (*p && *p != '/' && *p != ':') p++;
   if (*p) {
   	strncpy(host, ps, p - ps);
   	host[p - ps] = '\0';
   }
   if (*p == ':') {
   	p++;
   	ps = p;
   	while (*p && *p != '/')
   		port = port * 10 + (*p++ - '0');
   }
   if (*p == '/')
	path = p;
   else
   	path = "/";
   if (scheme == SCHEME_FTPGET || scheme == SCHEME_FTPPUT) {
   	p = path;
   	while (*p && *p != ';') p++;
   	if (*p) {
   		*p++ = '\0';
   		if (strncasecmp(p, "type=", 5) == 0) {
   			p += 5;
   			type = tolower(*p);
   		}
   	}
   }

#if TRANS_DEBUG
   fprintf(stderr, "Host: %s\n", host);
   fprintf(stderr, "Port: %d\n", port);
   fprintf(stderr, "User: %s\n", user);
   fprintf(stderr, "Pass: %s\n", pass);
   fprintf(stderr, "Path: %s\n", path);
   fprintf(stderr, "Type: %c\n", type);
#endif

   switch(scheme) {
        case SCHEME_HTTPGET:
		s = httpget(host, port, user, pass, path, opt_h, opt_d, opt_p);
		break;
	case SCHEME_FTPGET:
	case SCHEME_FTPPUT:
		s = ftpio(host, port, user, pass, path, type, opt_v);
		break;
	case SCHEME_URLGET:
		s = tcpget(host, port, user, pass, path);
		break;
   }

   return(s);
}
