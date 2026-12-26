// FenOsa · 2026-12-26 · GPL-3.0
package io.github.fenixosa67.feno

import android.text.SpannableStringBuilder
import android.text.Spanned
import android.text.style.ForegroundColorSpan
import org.json.JSONArray
import org.json.JSONObject

/** One word about how a server works: "VLESS", "WS", "REALITY". */
class Tag(val kind: Kind, val text: String) {
    enum class Kind { Protocol, Transport, Security, Format }

    companion object {
        private val transports = mapOf(
            "" to "TCP", "raw" to "TCP", "tcp" to "TCP", "ws" to "WS", "websocket" to "WS", "grpc" to "gRPC", "xhttp" to "XHTTP", "splithttp" to "XHTTP",
            "httpupgrade" to "HTTPUpgrade", "kcp" to "mKCP", "mkcp" to "mKCP", "http" to "HTTP/2", "h2" to "HTTP/2", "quic" to "QUIC",
        )
        private val builtIn = setOf("freedom", "blackhole", "dns", "loopback")

        /** The same words as in the desktop version, see src/ui/fenosa/ServerTags.cpp. */
        fun of(server: JSONObject): List<Tag> = runCatching { read(server) }.getOrDefault(emptyList())

        private fun read(server: JSONObject): List<Tag> {
            val name = server.optString("type")
            val xray = server.opt("xray")
            val tags = ArrayList<Tag>()
            if (name.isNotEmpty()) tags += Tag(Kind.Protocol, name)
            val transport: String
            val security: String
            if (xray != null) {
                val stream = wayOut((xray as? JSONArray) ?: (xray as JSONObject).getJSONArray("outbounds"))?.optJSONObject("streamSettings") ?: JSONObject()
                transport = stream.optString("network").ifEmpty { stream.optString("method") }
                security = stream.optString("security").lowercase()
            } else {
                val outbound = server.optJSONObject("outbound") ?: JSONObject()
                val tls = outbound.optJSONObject("tls")
                transport = outbound.optJSONObject("transport")?.optString("type").orEmpty()
                security = when {
                    tls?.optBoolean("enabled") != true -> ""
                    tls.optJSONObject("reality")?.optBoolean("enabled") == true -> "reality"
                    else -> "tls"
                }
            }
            // Only these three are carried in different ways; with the others the protocol says it all.
            if (name in setOf("VLESS", "VMess", "Trojan")) tags += Tag(Kind.Transport, transports[transport.lowercase()] ?: transport.uppercase())
            if (security == "tls" || security == "reality") tags += Tag(Kind.Security, security.uppercase())
            if (server.optBoolean("json")) tags += Tag(Kind.Format, "JSON")
            return tags
        }

        /** What is called "proxy", or the first that is a server at all. */
        private fun wayOut(outbounds: JSONArray): JSONObject? {
            val servers = outbounds.objects().filter { it.optString("protocol") !in builtIn }
            return servers.firstOrNull { it.optString("tag") == "proxy" } ?: servers.firstOrNull()
        }

        /** "VLESS · WS · TLS", each word in the colour that it has in the desktop version. */
        fun line(tags: List<Tag>, colors: Palette): CharSequence {
            val line = SpannableStringBuilder()
            fun put(text: String, color: Int) {
                val start = line.length
                line.append(text).setSpan(ForegroundColorSpan(color), start, line.length, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE)
            }
            for (tag in tags) {
                if (line.isNotEmpty()) put(" · ", colors.faint)
                put(
                    tag.text,
                    when (tag.kind) {
                        Kind.Protocol -> colors.muted
                        Kind.Transport -> colors.faint
                        Kind.Security -> if (tag.text == "REALITY") colors.good else colors.linked
                        Kind.Format -> colors.fair
                    },
                )
            }
            return line
        }
    }
}
