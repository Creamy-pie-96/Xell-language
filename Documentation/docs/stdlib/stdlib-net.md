# Networking (`net`)

The `net` module provides HTTP requests, file downloads, DNS/WHOIS lookups, connectivity checks, and system network diagnostics. It is a **Tier 2** module — import it with `bring * of net` before calling its functions.

## Quick Reference

### HTTP & Downloads
| Function | Signature | Description |
|----------|-----------|-------------|
| `http_get` | `http_get(url[, headers])` | Perform an HTTP GET request |
| `http_post` | `http_post(url, body[, headers])` | Perform an HTTP POST request |
| `http_put` | `http_put(url, body[, headers])` | Perform an HTTP PUT request |
| `http_delete` | `http_delete(url[, headers])` | Perform an HTTP DELETE request |
| `http_request` | `http_request(method, url[, body[, headers]])` | Perform an HTTP request with a custom method |
| `download` | `download(url, dest_path)` | Download a file from `url` to `dest_path` |
| `url_encode` | `url_encode(str)` | Percent-encode a string for URLs |
| `url_decode` | `url_decode(str)` | Decode a percent-encoded URL string |

### DNS & Host Diagnostics
| Function | Signature | Description |
|----------|-----------|-------------|
| `ping` | `ping(host[, count])` | Ping a host |
| `dns_lookup` | `dns_lookup(host)` | Perform a DNS lookup |
| `nslookup` | `nslookup(host)` | Query DNS records via `nslookup` |
| `host_lookup` | `host_lookup(host)` | Perform a host lookup |
| `whois` | `whois(domain)` | Query WHOIS information |
| `traceroute` | `traceroute(host)` | Trace the network route to `host` |
| `local_ip` | `local_ip()` | Return the local IP address |
| `public_ip` | `public_ip()` | Return the public IP address |

### System Network Tools
| Function | Signature | Description |
|----------|-----------|-------------|
| `netstat` | `netstat()` | Show network connections/statistics |
| `ss` | `ss()` | Show socket statistics |
| `ifconfig` | `ifconfig()` | Show network interface configuration |
| `ip_cmd` | `ip_cmd([args])` | Run `ip` command |
| `route` | `route()` | Show routing table |
| `iptables` | `iptables([args])` | Query/manage `iptables` |
| `ufw` | `ufw([args])` | Query/manage `ufw` firewall |
| `nc` | `nc(host, port)` | Netcat connection check |
| `telnet_connect` | `telnet_connect(host, port)` | Telnet connection check |
| `rsync` | `rsync(src, dst)` | Sync files via `rsync` |

## Example

```xell
bring * of net

ip = local_ip()
print(ip)

resp = http_get("https://example.com")
print(resp)
```
