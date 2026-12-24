// FenOsa · 2026-12-24 · GPL-3.0
package io.github.fenixosa67.probe

import android.app.Activity
import android.content.Intent
import android.os.Bundle
import android.util.Log
import android.widget.TextView
import java.net.HttpURLConnection
import java.net.URL
import kotlin.concurrent.thread

/** Opens the address of the intent and writes to the log how it went: "FenoProbe: <id> 200" or "FenoProbe: <id> no …". */
class Ask : Activity() {
    override fun onCreate(state: Bundle?) {
        super.onCreate(state)
        setContentView(TextView(this).apply { text = packageName })
        ask(intent)
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        ask(intent)
    }

    private fun ask(intent: Intent) {
        val address = intent.getStringExtra("url") ?: return
        val id = intent.getStringExtra("id")
        thread {
            val answer = try {
                val connection = URL(address).openConnection() as HttpURLConnection
                connection.connectTimeout = 8000
                connection.readTimeout = 8000
                connection.useCaches = false
                connection.setRequestProperty("Connection", "close")
                connection.responseCode.toString()
            } catch (error: Exception) {
                "no $error"
            }
            Log.i("FenoProbe", "$id $answer")
        }
    }
}
