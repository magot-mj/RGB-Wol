/* Hub Class A HTTP server (/hub/{manifest,state,command}) and /wol endpoint. */
#ifndef HTTP_H
#define HTTP_H

/* Start HTTP server on port 80 (serves both LAN and Tailscale interfaces). */
void http_start(const char *bearer_token, const char *opti_mac);

#endif /* HTTP_H */
