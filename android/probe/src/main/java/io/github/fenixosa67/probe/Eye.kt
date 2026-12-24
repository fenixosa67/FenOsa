// FenOsa · 2026-12-24 · GPL-3.0
package io.github.fenixosa67.probe

import android.app.Instrumentation
import android.graphics.Rect
import android.os.Bundle
import android.util.Base64
import android.view.accessibility.AccessibilityNodeInfo
import org.json.JSONArray
import org.json.JSONObject

/** Prints everything on the screen as JSON, packed as base64. */
class Eye : Instrumentation() {
    override fun onCreate(arguments: Bundle?) {
        super.onCreate(arguments)
        start()
    }

    override fun onStart() {
        val found = JSONArray()
        var root: AccessibilityNodeInfo? = null
        for (attempt in 1..20) {
            root = runCatching { uiAutomation.rootInActiveWindow }.getOrNull()
            if (root != null) break
            Thread.sleep(150)
        }
        root?.let { read(it, found) }
        finish(0, Bundle().apply { putString("screen", Base64.encodeToString(found.toString().toByteArray(), Base64.NO_WRAP)) })
    }

    private fun read(node: AccessibilityNodeInfo, found: JSONArray) {
        val place = Rect().also(node::getBoundsInScreen)
        if (node.isVisibleToUser) found.put(
            JSONObject().put("text", node.text?.toString().orEmpty()).put("about", node.contentDescription?.toString().orEmpty())
                .put("kind", node.className?.toString().orEmpty().substringAfterLast('.')).put("app", node.packageName?.toString().orEmpty())
                .put("place", JSONArray(listOf(place.left, place.top, place.right, place.bottom)))
                .put("checked", node.isChecked).put("selected", node.isSelected).put("enabled", node.isEnabled).put("focused", node.isFocused)
                .put("scrolls", node.isScrollable),
        )
        for (i in 0 until node.childCount) node.getChild(i)?.let { read(it, found) }
    }
}
