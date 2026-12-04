# Setting up piwakawaka

From nothing to answering for your mail domains, on an OpenBSD mail host
that already runs httpd(8) with TLS and acme-client(1). Run each step as
yourself, with doas where it says so. The names below are examples:
`example.org` and `example.net` are the mail domains, and
`mail.example.com` is the mail host.

## 1. The user, and the programs

    doas useradd -c piwakawaka -d /var/piwakawaka/autoconfig -s /sbin/nologin _piwakawaka
    make
    doas make install

`make install` makes `/var/piwakawaka/autoconfig`, puts autoconfig.cgi
in its `cgi-bin`, the script in `/usr/local/sbin`, and an example
`/etc/piwakawaka.conf` if there is none. `/var/piwakawaka` holds one
chroot for each part of piwakawaka, side by side, so that none can see
into another's. `_piwakawaka`'s home is the autoconfig one, since
slowcgi(8) chroots to it.

## 2. The settings

Edit `/etc/piwakawaka.conf`, as piwakawaka.conf(5) describes. Leave out
`certificate` and `key` until step 5 has made them.

## 3. The names

Each mail domain needs three names leading to the mail host: the
domain itself, `example.org`, which is the front door for people, and
`autoconfig.example.org` and `ua-auto-config.example.org`, where mail
programs look. The same goes for `example.net`. For the two longer
names a CNAME to the mail host's own name is simplest; the domain
itself cannot be a CNAME, so give it the mail host's A and AAAA
records.

If the zone is on Cloudflare, make them all **DNS only**, not proxied.
The proxy would answer for them itself, it would see every password
that goes through `/password`, and it can turn mail programs away as
robots.

If an older service already answers on any of those names, such as a
redirect rule at Cloudflare for the domain itself, remove it first.

## 4. The slowcgi instance

piwakawaka.cgi runs under a slowcgi(8) of its own, as `_piwakawaka`, so
that the signing key is out of reach of httpd and of any other CGI
program:

    doas ln -s /etc/rc.d/slowcgi /etc/rc.d/slowcgi_piwakawaka
    doas rcctl enable slowcgi_piwakawaka
    doas rcctl set slowcgi_piwakawaka flags -u _piwakawaka -s /var/www/run/piwakawaka-autoconfig.sock
    doas rcctl start slowcgi_piwakawaka
    ls -l /var/www/run

Enable it before setting its flags: rcctl(8) sets flags only for a
service that is enabled, and says so. Without the flags, rc.d takes the
slowcgi that is already running for other CGI programs, if there is
one, for this one, and `start` prints nothing.
`piwakawaka-autoconfig.sock` must be in `/var/www/run`.

## 5. The certificate

One certificate for all the names, with a key of its own, so that the
key smtpd(8) uses never goes into the chroot. Its first name is the one
an Apple device shows as "Signed by" when it installs a profile; the
mail host's own name is the natural one, since that is the name people
will see in their settings. In `/etc/acme-client.conf`:

    domain mail-autoconfig {
        domain name mail.example.com
        alternative names { example.org autoconfig.example.org ua-auto-config.example.org example.net autoconfig.example.net ua-auto-config.example.net }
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
aliases. Check, too, that it sends anything else to https, so that
someone who types the domain into a browser without `https://` still
arrives. Then:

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

and open `https://example.org/` on a phone.

Text pasted into ksh(1), as into a heredoc, loses its tabs, so use
spaces in anything pasted into a configuration file this way.

## 11. Changing passwords

The password part lets people change their own passwords at
`https://example.org/password`. It needs its own user, a key pair, a
listener in dovecot, its own slowcgi instance, a location in httpd and
a line in root's crontab. Steps 1 to 10 come first.

The user, whose home is the chroot that `make install` made:

    doas useradd -c "piwakawaka passwords" -d /var/piwakawaka/password -s /sbin/nologin _piwakawaka_pw
    make && doas make install

(`make install` refuses to go on without the user, so on a new host
make both users before installing.)

The key pair that seals requests. The private half stays in
`/etc/piwakawaka`, for root alone:

    doas piwakawaka-passwd -g

Add `mail-from` to `/etc/piwakawaka.conf`: the address that the mail
saying "your password has been changed" comes from. To be copied on
that mail yourself, add `mail-cc` too, with your address. Then:

    doas piwakawaka update

dovecot's auth service needs a second listener, in the chroot. Add it
inside the `service auth` block that is already in dovecot's
configuration (on a stock install, `/etc/dovecot/conf.d/10-master.conf`),
or add the block if there is none. Check that the file is read at all:
a `dovecot.conf` without `!include conf.d/*.conf` ignores `conf.d`, and
then the block goes in `dovecot.conf` itself. `doas doveconf -n` shows
what dovecot sees.

    service auth {
      unix_listener /var/piwakawaka/password/run/auth {
        mode = 0600
        user = _piwakawaka_pw
      }
    }

then:

    doas doveconf -n >/dev/null && doas rcctl reload dovecot
    ls -l /var/piwakawaka/password/run

The slowcgi instance:

    doas ln -s /etc/rc.d/slowcgi /etc/rc.d/slowcgi_piwakawaka_pw
    doas rcctl enable slowcgi_piwakawaka_pw
    doas rcctl set slowcgi_piwakawaka_pw flags -u _piwakawaka_pw -s /var/www/run/piwakawaka-password.sock
    doas rcctl start slowcgi_piwakawaka_pw

In `/etc/httpd.conf`, the `/password` location from the example, before
the `/*` one, since httpd takes the first that matches. Then:

    doas httpd -n && doas rcctl reload httpd

Last, in root's crontab (`doas crontab -e`):

    * * * * * /usr/local/sbin/piwakawaka-passwd

It prints nothing unless something is wrong, so cron mails root only
then. Each change, and each request it turns down, goes to
`/var/log/authlog`.

To try it, change the password of an account you can read, and watch:

    doas tail -f /var/log/authlog

Within a minute it should say `password changed`, and the account
should get a mail saying so.

## Upgrading from the layout before decision 0003

Until decision 0003, the CGI was `piwakawaka.cgi`, chrooted to
`/var/piwakawaka`, and the pages for people were on
`autoconfig.example.org`. Now it is `autoconfig.cgi`, chrooted to
`/var/piwakawaka/autoconfig`, and they are on the domain itself.
`autoconfig.example.org/` and its old links redirect there, so nothing
that people were given stops working.

In this order, so that the old CGI goes on answering until the new one
is in place:

1. The domain itself, for each mail domain, as in step 3: remove any
   redirect rule for it at Cloudflare, then point it at the mail host,
   DNS only.
2. The new names in the certificate, as in step 5, then
   `doas acme-client -v mail-autoconfig`.
3. The new chroot, and the programs:

       doas useradd -c "piwakawaka passwords" -d /var/piwakawaka/password -s /sbin/nologin _piwakawaka_pw
       doas rcctl stop slowcgi_piwakawaka
       doas mkdir -m 0755 /var/piwakawaka/autoconfig
       doas mv /var/piwakawaka/cgi-bin /var/piwakawaka/etc /var/piwakawaka/autoconfig/
       doas usermod -d /var/piwakawaka/autoconfig _piwakawaka
       make && doas make install
       doas rm /var/piwakawaka/autoconfig/cgi-bin/piwakawaka.cgi /usr/local/man/man8/piwakawaka.cgi.8

   `make install` installs the password part too, so it needs that
   part's user, `_piwakawaka_pw`, which step 11 would otherwise make.
   And once the password chroot exists, `piwakawaka update` wants that
   part's key and `mail-from` as well, so make the key now, and add
   `mail-from` to `/etc/piwakawaka.conf`, as in step 11:

       doas piwakawaka-passwd -g

4. In `/etc/httpd.conf`, the domains themselves as aliases,
   `root "/cgi-bin/autoconfig.cgi"`, and
   `fastcgi socket "/run/piwakawaka-autoconfig.sock"`, as in step 6,
   since the socket is renamed to match the password part's. Then:

       doas rcctl set slowcgi_piwakawaka flags -u _piwakawaka -s /var/www/run/piwakawaka-autoconfig.sock
       doas httpd -n && doas rcctl reload httpd
       doas rcctl start slowcgi_piwakawaka
       doas piwakawaka update
       doas rm /var/www/run/piwakawaka.sock

5. Try it, as in step 10, and check that
   `https://autoconfig.example.org/` sends a browser to
   `https://example.org/setup`.

Between 1 and 4 the domain itself leads to the mail host before httpd
has a server for it, so a browser that tries it then gets a
certificate warning instead of the old redirect. Do 1 to 4 in one
sitting.
