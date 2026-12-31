/*
 * Project: Wyrm OS
 * Date: 2027-01-01
 * Authors: kwan, oda, sokpheng001
 *
 * TCP connections as a client (RFC 9293), one at a time, over the stack in lib/netstack.c:
 * open, send, receive and close, polled like the rest of the stack. Sending waits for each
 * segment's acknowledgement before the next (simple, and enough for a Pi 4's first
 * uses); received bytes are kept in order in a ring and acknowledged at once. Segments
 * are believed only from the peer's address and port to our port, and inside the
 * window; a reset or SYN that does not hit the exact next sequence number is answered
 * with an ACK instead of being obeyed (RFC 5961 3.2, 4.2), so a stranger guessing
 * numbers cannot close the connection blindly.
 */

#include "lib/netstack.h"
#include "lib/string.h"

static u32 rx_free(const struct netstack_tcp *c)
{
	return NETSTACK_TCP_RX_SIZE - c->rx_len;
}

/* Send one segment of the connection: flags, sequence number seq, len data bytes, an MSS
 * option on a SYN. The acknowledgement and window are always the current ones. */
static bool tcp_out(struct netstack *s, u8 flags, u32 seq, const u8 *data, u32 len)
{
	struct netstack_tcp *c = &s->tcp;
	u8 *ipp = s->frame + ETH_HDR_SIZE;
	u32 wnd = rx_free(c);
	struct tcp_seg t = {.sport = c->local_port,
			    .dport = c->port,
			    .seq = seq,
			    .ack = (flags & TCP_ACK) ? c->rcv_nxt : 0,
			    .flags = flags,
			    .window = (u16)(wnd > 0xffffu ? 0xffffu : wnd),
			    .mss = (flags & TCP_SYN) ? NETSTACK_TCP_MSS : 0};
	u32 hdr = t.mss ? TCP_HDR_SIZE + 4u : TCP_HDR_SIZE;

	eth_put(s->frame, c->mac, s->card->mac, ETH_TYPE_IPV4);
	u32 l = ipv4_put(ipp, s->ip, c->ip, IP_PROTO_TCP, s->next_id++, hdr + len);

	l += tcp_put(ipp + l, s->ip, c->ip, &t, data, len);
	if (flags & TCP_ACK)
		c->wnd_sent = t.window;
	return s->card->send(s->card->ctx, s->frame, ETH_HDR_SIZE + l);
}

static void send_ack(struct netstack *s)
{
	(void)tcp_out(s, TCP_ACK, s->tcp.snd_nxt, NULL, 0);
}

/* The answer to a SYN: only one acknowledging our SYN is taken (RFC 9293 3.10.7.3). */
static void syn_sent(struct netstack *s, const struct tcp_seg *t)
{
	struct netstack_tcp *c = &s->tcp;
	bool ack = (t->flags & TCP_ACK) != 0;

	if (ack && (tcp_seq_le(t->ack, c->iss) || tcp_seq_lt(c->snd_nxt, t->ack))) {
		if (!(t->flags & TCP_RST))
			(void)tcp_out(s, TCP_RST, t->ack, NULL, 0);
		return;
	}
	if (t->flags & TCP_RST) {
		if (ack) {
			c->refused = true;
			c->state = NETSTACK_TCP_CLOSED;
		}
		return;
	}
	/* A SYN without ACK (both ends opening at once) is not taken: we only connect. */
	if (!(t->flags & TCP_SYN) || !ack)
		return;
	c->rcv_nxt = t->seq + 1u;
	c->snd_una = t->ack;
	c->snd_wnd = t->window;
	c->snd_wl1 = t->seq;
	c->snd_wl2 = t->ack;
	c->snd_mss = t->mss == 0		 ? NETSTACK_TCP_DEFAULT_MSS
		     : t->mss < NETSTACK_TCP_MSS ? t->mss
						 : NETSTACK_TCP_MSS;
	c->state = NETSTACK_TCP_ESTABLISHED;
	send_ack(s);
}

/* Take the in-order part of t's data into the ring, as much as fits. */
static void take_data(struct netstack_tcp *c, const struct tcp_seg *t)
{
	u32 skip = c->rcv_nxt - t->seq; /* bytes we already have */

	if (!tcp_seq_le(t->seq, c->rcv_nxt) || skip >= t->data_len)
		return; /* a later piece (taken when it comes again in order) or nothing new */
	u32 n = t->data_len - skip, room = rx_free(c);

	if (n > room)
		n = room;
	for (u32 i = 0; i < n; i++)
		c->rx[(c->rx_start + c->rx_len + i) % NETSTACK_TCP_RX_SIZE] = t->data[skip + i];
	c->rx_len += n;
	c->rcv_nxt += n;
}

void netstack_tcp_input(struct netstack *s, const struct ipv4_hdr *h, const u8 *p)
{
	struct netstack_tcp *c = &s->tcp;
	struct tcp_seg t;

	if (!tcp_parse(h->src, h->dst, p, h->data_len, &t) || c->state == NETSTACK_TCP_CLOSED ||
	    !inet_same_ip(h->src, c->ip) || t.sport != c->port || t.dport != c->local_port) {
		s->stats.tcp_unasked++;
		return;
	}
	if (c->state == NETSTACK_TCP_SYN_SENT) {
		syn_sent(s, &t);
		return;
	}
	/* RFC 9293 3.10.7.4, first: the sequence number. Not acceptable: ACK (unless a
	 * reset). This also answers a FIN the peer sends again after we acknowledged it. */
	if (!tcp_acceptable(t.seq, tcp_seg_len(&t), c->rcv_nxt, rx_free(c))) {
		if (!(t.flags & TCP_RST))
			send_ack(s);
		return;
	}
	if (t.flags & TCP_RST) {
		if (t.seq == c->rcv_nxt) {
			c->reset = true;
			c->state = NETSTACK_TCP_CLOSED;
		} else {
			s->stats.tcp_challenged++;
			send_ack(s);
		}
		return;
	}
	if (t.flags & TCP_SYN) {
		s->stats.tcp_challenged++;
		send_ack(s);
		return;
	}
	if (!(t.flags & TCP_ACK))
		return;
	if (tcp_seq_lt(c->snd_nxt, t.ack)) {
		send_ack(s); /* acknowledges something not yet sent */
		return;
	}
	if (tcp_seq_lt(c->snd_una, t.ack))
		c->snd_una = t.ack;
	/* The window, from the newest segment only (SND.WL1, SND.WL2). */
	if (tcp_seq_le(c->snd_una, t.ack) &&
	    (tcp_seq_lt(c->snd_wl1, t.seq) ||
	     (c->snd_wl1 == t.seq && tcp_seq_le(c->snd_wl2, t.ack)))) {
		c->snd_wnd = t.window;
		c->snd_wl1 = t.seq;
		c->snd_wl2 = t.ack;
	}
	bool fin_acked = c->fin_sent && c->snd_una == c->snd_nxt;

	if (fin_acked && c->state == NETSTACK_TCP_FIN_WAIT_1)
		c->state = NETSTACK_TCP_FIN_WAIT_2;
	else if (fin_acked && c->state == NETSTACK_TCP_CLOSING)
		c->state = NETSTACK_TCP_TIME_WAIT;
	else if (fin_acked && c->state == NETSTACK_TCP_LAST_ACK) {
		c->state = NETSTACK_TCP_CLOSED;
		return;
	}
	bool receiving = c->state == NETSTACK_TCP_ESTABLISHED ||
			 c->state == NETSTACK_TCP_FIN_WAIT_1 || c->state == NETSTACK_TCP_FIN_WAIT_2;
	bool answer = false;

	if (receiving && t.data_len) {
		take_data(c, &t);
		answer = true;
	}
	/* The peer's FIN counts only once everything before it is in. */
	if (receiving && (t.flags & TCP_FIN) && t.seq + t.data_len == c->rcv_nxt) {
		c->rcv_nxt++;
		c->peer_fin = true;
		c->state = c->state == NETSTACK_TCP_ESTABLISHED	 ? NETSTACK_TCP_CLOSE_WAIT
			   : c->state == NETSTACK_TCP_FIN_WAIT_1 ? NETSTACK_TCP_CLOSING
								 : NETSTACK_TCP_TIME_WAIT;
		answer = true;
	}
	if (answer)
		send_ack(s);
}

/* The next retransmission timeout after rto. */
static u32 backoff(u32 rto)
{
	return rto * 2u > NETSTACK_TCP_RTO_MAX_MS ? NETSTACK_TCP_RTO_MAX_MS : rto * 2u;
}

enum netstack_tcp_result netstack_tcp_connect(struct netstack *s, const u8 ip[4], u16 port,
					      u16 local_port, u32 iss, u32 wait_ms)
{
	struct netstack_tcp *c = &s->tcp;
	u8 hop[INET_IP_SIZE];

	if (!s->has_address)
		return NETSTACK_TCP_NO_ADDRESS;
	if (port == 0 || local_port == 0)
		return NETSTACK_TCP_BAD_PORT;
	if (c->state != NETSTACK_TCP_CLOSED && c->state != NETSTACK_TCP_TIME_WAIT)
		return NETSTACK_TCP_BUSY;
	if (!inet_next_hop(s->ip, s->mask, s->gateway, ip, hop))
		return NETSTACK_TCP_NO_ROUTE;
	u64 start = s->now_ms();

	memset(c, 0, sizeof(*c)); /* CLOSED: nothing is taken while resolving */
	memcpy(c->ip, ip, INET_IP_SIZE);
	c->port = port;
	c->local_port = local_port;
	if (!netstack_resolve(s, ip, c->mac, wait_ms))
		return NETSTACK_TCP_NO_ROUTE;
	c->iss = iss;
	c->snd_una = iss;
	c->snd_nxt = iss + 1u;
	c->state = NETSTACK_TCP_SYN_SENT;

	u32 rto = NETSTACK_TCP_RTO_MS;
	u64 sent = s->now_ms();

	(void)tcp_out(s, TCP_SYN, iss, NULL, 0);
	for (;;) {
		u64 now = s->now_ms();

		if (c->state == NETSTACK_TCP_ESTABLISHED)
			return NETSTACK_TCP_OK;
		if (c->state == NETSTACK_TCP_CLOSED)
			return c->refused ? NETSTACK_TCP_REFUSED : NETSTACK_TCP_RESET;
		if (now - start > wait_ms) {
			c->state = NETSTACK_TCP_CLOSED; /* a late answer is not taken */
			return NETSTACK_TCP_TIMEOUT;
		}
		if (now - sent >= rto) {
			sent = now;
			rto = backoff(rto);
			s->stats.tcp_resent++;
			(void)tcp_out(s, TCP_SYN, iss, NULL, 0);
		}
		netstack_poll(s, NULL, 0, NULL);
	}
}

void netstack_tcp_abort(struct netstack *s)
{
	struct netstack_tcp *c = &s->tcp;

	if (c->state != NETSTACK_TCP_CLOSED && c->state != NETSTACK_TCP_SYN_SENT &&
	    c->state != NETSTACK_TCP_TIME_WAIT)
		(void)tcp_out(s, TCP_RST, c->snd_nxt, NULL, 0);
	c->state = NETSTACK_TCP_CLOSED;
}

/* Wait until everything sent is acknowledged, sending again from the first byte not yet
 * acknowledged; first is the sequence number of data[0], fin whether a FIN follows the
 * data. */
static enum netstack_tcp_result wait_acked(struct netstack *s, u32 first, const u8 *data, u32 len,
					   bool fin, u64 start, u32 wait_ms)
{
	struct netstack_tcp *c = &s->tcp;
	u32 rto = NETSTACK_TCP_RTO_MS;
	u64 sent = s->now_ms();

	while (tcp_seq_lt(c->snd_una, c->snd_nxt)) {
		u64 now = s->now_ms();

		if (c->reset || c->state == NETSTACK_TCP_CLOSED)
			return NETSTACK_TCP_RESET;
		if (now - start > wait_ms) {
			netstack_tcp_abort(s);
			return NETSTACK_TCP_TIMEOUT;
		}
		if (now - sent >= rto) {
			u32 done = c->snd_una - first, n = done < len ? len - done : 0;

			if (c->snd_wnd && n > c->snd_wnd)
				n = c->snd_wnd; /* the window may have shrunk */
			sent = now;
			rto = backoff(rto);
			s->stats.tcp_resent++;
			(void)tcp_out(s, (u8)(TCP_ACK | (n ? TCP_PSH : 0u) | (fin ? TCP_FIN : 0u)),
				      c->snd_una, n ? data + done : NULL, n);
		}
		netstack_poll(s, NULL, 0, NULL);
	}
	return NETSTACK_TCP_OK;
}

enum netstack_tcp_result netstack_tcp_send(struct netstack *s, const void *data, u32 len,
					   u32 wait_ms)
{
	struct netstack_tcp *c = &s->tcp;
	const u8 *d = data;
	u64 start = s->now_ms();

	if (c->reset)
		return NETSTACK_TCP_RESET;
	if (c->state != NETSTACK_TCP_ESTABLISHED && c->state != NETSTACK_TCP_CLOSE_WAIT)
		return NETSTACK_TCP_NOT_OPEN;
	for (u32 done = 0; done < len;) {
		u32 n = len - done;

		if (n > c->snd_mss)
			n = c->snd_mss;
		if (n > c->snd_wnd)
			n = c->snd_wnd ? c->snd_wnd : 1u; /* a closed window: probe with one byte */
		u32 first = c->snd_nxt;

		c->snd_nxt += n;
		(void)tcp_out(s, TCP_ACK | TCP_PSH, first, d + done, n);
		enum netstack_tcp_result r =
		    wait_acked(s, first, d + done, n, false, start, wait_ms);

		if (r != NETSTACK_TCP_OK)
			return r;
		done += n;
	}
	return NETSTACK_TCP_OK;
}

enum netstack_tcp_result netstack_tcp_recv(struct netstack *s, void *buf, u32 max, u32 wait_ms,
					   u32 *got)
{
	struct netstack_tcp *c = &s->tcp;
	u8 *b = buf;
	u64 start = s->now_ms();

	*got = 0;
	for (;;) {
		if (c->reset)
			return NETSTACK_TCP_RESET;
		if (c->rx_len)
			break;
		if (c->peer_fin || c->state == NETSTACK_TCP_CLOSED)
			return NETSTACK_TCP_NOT_OPEN;
		if (s->now_ms() - start > wait_ms)
			return NETSTACK_TCP_TIMEOUT;
		netstack_poll(s, NULL, 0, NULL);
	}
	u32 n = c->rx_len < max ? c->rx_len : max;

	for (u32 i = 0; i < n; i++)
		b[i] = c->rx[(c->rx_start + i) % NETSTACK_TCP_RX_SIZE];
	c->rx_start = (c->rx_start + n) % NETSTACK_TCP_RX_SIZE;
	c->rx_len -= n;
	*got = n;
	/* Tell the peer when a window it saw as (nearly) closed opens again. */
	if (!c->peer_fin && c->wnd_sent < NETSTACK_TCP_MSS && rx_free(c) >= NETSTACK_TCP_MSS)
		send_ack(s);
	return NETSTACK_TCP_OK;
}

enum netstack_tcp_result netstack_tcp_close(struct netstack *s, u32 wait_ms)
{
	struct netstack_tcp *c = &s->tcp;
	u64 start = s->now_ms();

	if (c->reset)
		return NETSTACK_TCP_RESET;
	if (c->state == NETSTACK_TCP_SYN_SENT) {
		c->state = NETSTACK_TCP_CLOSED;
		return NETSTACK_TCP_OK;
	}
	if (c->state == NETSTACK_TCP_ESTABLISHED)
		c->state = NETSTACK_TCP_FIN_WAIT_1;
	else if (c->state == NETSTACK_TCP_CLOSE_WAIT)
		c->state = NETSTACK_TCP_LAST_ACK;
	else
		return NETSTACK_TCP_NOT_OPEN;
	u32 first = c->snd_nxt;

	c->fin_sent = true;
	c->snd_nxt++;
	(void)tcp_out(s, TCP_FIN | TCP_ACK, first, NULL, 0);
	enum netstack_tcp_result r = wait_acked(s, first, NULL, 0, true, start, wait_ms);

	if (r != NETSTACK_TCP_OK)
		return c->state == NETSTACK_TCP_CLOSED && !c->reset ? NETSTACK_TCP_OK : r;
	/* Our FIN is acknowledged: wait for the peer's. */
	while (c->state == NETSTACK_TCP_FIN_WAIT_2) {
		if (s->now_ms() - start > wait_ms) {
			netstack_tcp_abort(s);
			return NETSTACK_TCP_TIMEOUT;
		}
		netstack_poll(s, NULL, 0, NULL);
	}
	return c->reset ? NETSTACK_TCP_RESET : NETSTACK_TCP_OK;
}

const char *netstack_tcp_text(enum netstack_tcp_result r)
{
	switch (r) {
	case NETSTACK_TCP_OK:
		return "done";
	case NETSTACK_TCP_NO_ADDRESS:
		return "no address";
	case NETSTACK_TCP_NO_ROUTE:
		return "no route";
	case NETSTACK_TCP_BAD_PORT:
		return "bad port";
	case NETSTACK_TCP_BUSY:
		return "a connection is open";
	case NETSTACK_TCP_REFUSED:
		return "refused";
	case NETSTACK_TCP_TIMEOUT:
		return "timed out";
	case NETSTACK_TCP_RESET:
		return "reset by the peer";
	case NETSTACK_TCP_NOT_OPEN:
		return "not open";
	}
	return "unknown";
}
