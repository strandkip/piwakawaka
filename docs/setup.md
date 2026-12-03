# Setting up piwakawaka

From nothing to answering for your mail domains, on an OpenBSD mail host
that already runs httpd(8) with TLS and acme-client(1). Run each step as
yourself, with doas where it says so. The names below are examples:
`example.org` and `example.net` are the mail domains, and
`mail.example.com` is the mail host.

## 1. The user, and the programs

    doas useradd -c piwakawaka -d /var/piwakawaka -s /sbin/nologin _piwakawaka
    make
    doas make install

`make install` makes `/var/piwakawaka`, puts the CGI in its `cgi-bin`,
the script in `/usr/local/sbin`, and an example `/etc/piwakawaka.conf`
if there is none.

## 2. The settings

Edit `/etc/piwakawaka.conf`, as piwakawaka.conf(5) describes. Leave out
`certificate` and `key` until step 5 has made them.

## 3. The names

Each mail domain needs two names leading to the mail host:
`autoconfig.example.org` and `ua-auto-config.example.org`, and the same
for `example.net`. A CNAME to the mail host's own name is simplest. If
the zone is on Cloudflare, make them **DNS only**, not proxied: the
proxy would answer for them itself.

If an older service already answers on any of those names, remove it
first.

## 4. The slowcgi instance

piwakawaka.cgi runs under a slowcgi(8) of its own, as `_piwakawaka`, so
that the signing key is out of reach of httpd and of any other CGI
program:

    doas ln -s /etc/rc.d/slowcgi /etc/rc.d/slowcgi_piwakawaka
    doas rcctl enable slowcgi_piwakawaka
    doas rcctl set slowcgi_piwakawaka flags -u _piwakawaka -s /var/www/run/piwakawaka.sock
    doas rcctl start slowcgi_piwakawaka
    ls -l /var/www/run

Enable it before setting its flags: rcctl(8) sets flags only for a
service that is enabled, and says so. Without the flags, rc.d takes the
slowcgi that is already running for other CGI programs, if there is
one, for this one, and `start` prints nothing. `piwakawaka.sock` must
be in `/var/www/run`.

## 5. The certificate

One certificate for all the names, with a key of its own, so that the
key smtpd(8) uses never goes into the chroot. Its first name is the one
an Apple device shows as "Signed by" when it installs a profile; the
mail host's own name is the natural one, since that is the name people
will see in their settings. In `/etc/acme-client.conf`:

    domain mail-autoconfig {
        domain name mail.example.com
        alternative names { autoconfig.example.org ua-auto-config.example.org autoconfig.example.net ua-auto-config.example.net }
        domain key "/etc/ssl/private/mail-autoconfig.key" ecdsa
        domain full chain certificate "/etc/ssl/mail-autoconfig.fullchain.pem"
        sign with letsencrypt
    }

`mail-autoconfig` is only a handle for acme-client; `domain name` sets
the certificate's first name, so the mail host's own certificate can
keep its handle.

httpd must answer acme-client's challenges for every one of those names
on port 80. A request for a name no server lists goes to the first
server on its port, so if the host's first port 80 server answers the
challenges, nothing more is needed; otherwise add the names to it as
aliases. Then:

    doas httpd -n && doas rcctl reload httpd
    doas acme-client -v mail-autoconfig

## 6. httpd

Add the server in `/usr/local/share/examples/piwakawaka/httpd.conf` to
`/etc/httpd.conf`, with your names, listening as your other TLS servers
do. Then:

    doas httpd -n && doas rcctl reload httpd

## 7. Sign, and start

Add `certificate` and `key` to `/etc/piwakawaka.conf`, naming the files
from step 5, then:

    doas piwakawaka update

It prints nothing if all is well. If it complains, fix what it says and
run it again.

## 8. The DNS records

    doas piwakawaka records

prints a TXT record and five SRV records for each domain. Add them to
each zone as they are. The TXT record holds a digest of the PACC
document, so it changes whenever `name`, `short-name`, `imap` or
`submission` do: run this again after changing any of them.

## 9. Renewals

In `/etc/daily.local`, after acme-client renews the certificate, reload
httpd and copy it again:

    if acme-client mail-autoconfig; then
        rcctl reload httpd
        /usr/local/sbin/piwakawaka update
    fi

## 10. Try it

    ftp -o - https://autoconfig.example.org/records

and open `https://autoconfig.example.org/` on a phone.

Text pasted into ksh(1), as into a heredoc, loses its tabs, so use
spaces in anything pasted into a configuration file this way.
