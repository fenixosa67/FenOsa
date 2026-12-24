// FenOsa · 2026-12-24 · GPL-3.0
package io.github.fenixosa67.feno

import android.annotation.SuppressLint
import android.annotation.TargetApi
import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.net.VpnService
import android.os.Build
import android.service.quicksettings.TileService

/** The switch in the quick settings of Android. */
@TargetApi(24)
class Tile : TileService() {
    override fun onStartListening() {
        val tile = qsTile ?: return
        tile.state = if (Link.isOff) android.service.quicksettings.Tile.STATE_INACTIVE else android.service.quicksettings.Tile.STATE_ACTIVE
        tile.label = Link.server?.name ?: "Feno"
        tile.updateTile()
    }

    override fun onClick() {
        when {
            !Link.isOff -> Tunnel.stop(this)
            Store.selectedServer() == null || runCatching { VpnService.prepare(this) }.getOrNull() != null -> open()
            else -> Tunnel.start(this)
        }
    }

    @SuppressLint("StartActivityAndCollapseDeprecated")
    @Suppress("DEPRECATION")
    private fun open() {
        val intent = Intent(this, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        if (Build.VERSION.SDK_INT >= 34) {
            startActivityAndCollapse(PendingIntent.getActivity(this, 2, intent, PendingIntent.FLAG_IMMUTABLE))
        } else {
            startActivityAndCollapse(intent)
        }
    }

    companion object {
        fun refresh() {
            runCatching { TileService.requestListeningState(Core.app, ComponentName(Core.app, Tile::class.java)) }
        }
    }
}

/** Connects when the phone has started, if the user wants that, and goes on after an update of the app. */
class Boot : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent) {
        if (intent.action == Intent.ACTION_MY_PACKAGE_REPLACED) Updates.installed()
        val go = when (intent.action) {
            Intent.ACTION_BOOT_COMPLETED -> Store.onBoot
            Intent.ACTION_MY_PACKAGE_REPLACED -> Store.wanted
            else -> false
        }
        if (go && Link.isOff && Store.selectedServer() != null && runCatching { VpnService.prepare(context) }.getOrNull() == null) Tunnel.start(context)
    }
}
