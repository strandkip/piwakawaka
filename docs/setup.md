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
    doas rcctl set slowcgi_piwakawaka flags -u _piwakawaka -s /var/www/run/piwakawaka.sock
    doas rcctl enable slowcgi_piwakawaka
    doas rcctl start slowcgi_piwakawaka

## 5. The certificate

One certificate for all the names. In `/etc/acme-client.conf`:

    domain autoconfig.example.org {
        alternative names { ua-auto-config.example.org autoconfig.example.net ua-auto-config.example.net }
        domain key "/etc/ssl/private/autoconfig.example.org.key"
        domain full chain certificate "/etc/ssl/autoconfig.example.org.fullchain.pem"
        sign with letsencrypt
    }

httpd must answer acme-client's challenges for every one of those names
on port 80, as it does for the host's other names: add them to that
server, as aliases. Then:

    doas httpd -n && doas rcctl reload httpd
    doas acme-client -v autoconfig.example.org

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

    if acme-client autoconfig.example.org; then
        rcctl reload httpd
        /usr/local/sbin/piwakawaka update
    fi

## 10. Try it

    ftp -o - https://autoconfig.example.org/records

and open `https://autoconfig.example.org/` on a phone.
