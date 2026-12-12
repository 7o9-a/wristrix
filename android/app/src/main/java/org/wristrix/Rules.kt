package org.wristrix

/** What the watch is doing right now. */
enum class Watch { NONE, FREE, OTHER_APP, OUR_APP }

enum class Delivery {
    /** Bring the watch app to the front. */
    OPEN,
    /** An ordinary notification, which the Pebble app passes on with its reply buttons. */
    NOTIFY,
    /** The watch app is open and shows the message itself, or the chat was in front a moment ago. */
    NOTHING,
}

/** Decides how a message reaches the wearer without getting in the way. */
class Rules {
    private val opened = HashMap<Long, Long>()

    fun decide(m: Incoming, watch: Watch, now: Long): Delivery = when {
        watch == Watch.OUR_APP -> Delivery.NOTHING
        watch == Watch.NONE || watch == Watch.OTHER_APP || !m.popup -> Delivery.NOTIFY
        // Nobody wants last night's messages to take over the watch when the connection comes back
        now - m.at > OLD_MS -> Delivery.NOTIFY
        // A lively group comes to the front once, not with every line
        !m.dm && now - (opened[m.chat] ?: 0) < BUSY_GROUP_MS -> Delivery.NOTHING
        else -> Delivery.OPEN
    }

    fun opened(m: Incoming, now: Long) {
        opened[m.chat] = now
    }

    companion object {
        const val OLD_MS = 10 * 60_000L
        const val BUSY_GROUP_MS = 2 * 60_000L
    }
}
