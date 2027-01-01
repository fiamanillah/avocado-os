package com.avocado.companion.ui.screens

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Sync
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.local.DailyStatEntity
import com.avocado.companion.ui.MainViewModel
import com.avocado.companion.ui.components.CardTone
import com.avocado.companion.ui.components.Eyebrow
import com.avocado.companion.ui.components.FolioCard
import com.avocado.companion.ui.components.IconAction
import com.avocado.companion.ui.components.ProgressLine
import com.avocado.companion.ui.components.ScreenHeader
import com.avocado.companion.ui.components.ScreenPadding
import com.avocado.companion.ui.components.SectionLabel
import com.avocado.companion.ui.components.SegmentedControl
import com.avocado.companion.ui.components.Space
import com.avocado.companion.ui.components.StatTile
import com.avocado.companion.ui.theme.Folio
import com.avocado.companion.ui.theme.MetricStyle
import java.time.DayOfWeek
import java.time.LocalDate
import java.time.format.TextStyle
import java.time.temporal.WeekFields
import java.util.Locale

private data class WeeklyStat(val label: String, val minutes: Int, val pages: Int, val isCurrent: Boolean)
private data class GenreStat(val genre: String, val bookCount: Int, val hours: Float)

@Composable
fun StatsScreen(vm: MainViewModel, books: List<BookEntity>, dailyStats: List<DailyStatEntity>) {
    val statsByDate = remember(dailyStats) { dailyStats.associateBy { it.dateKey } }
    val statsSummary by vm.statsSummary.collectAsState()
    val lastSyncTs by vm.lastSyncTs.collectAsState()
    val today = remember(lastSyncTs, dailyStats.size) { LocalDate.now() }
    var selectedDay by remember(today, statsByDate) { mutableStateOf(today to statsByDate[today.toString()]) }
    var chartTab by remember { mutableIntStateOf(0) } // 0 = Pages, 1 = Minutes

    val settings by vm.settings.collectAsState()
    val dailyGoal = (statsSummary?.dailyGoalMin ?: settings?.dailyGoalMin ?: 30).coerceAtLeast(1)
    val yearlyGoal = (statsSummary?.yearlyBookGoal ?: settings?.yearlyBookGoal ?: 24).coerceAtLeast(1)

    val computedTotalMinutes = remember(dailyStats) { dailyStats.sumOf { it.minutes } }
    val computedTotalPages = remember(dailyStats) { dailyStats.sumOf { it.pages } }
    val totalMinutes = statsSummary?.totalMinutes?.takeIf { it > 0 } ?: computedTotalMinutes
    val totalPages = statsSummary?.totalPages?.takeIf { it > 0 } ?: computedTotalPages
    val computedFinishedBooks = remember(books) { books.count { it.finished || it.progressPct >= 100 } }
    val finishedYear = statsSummary?.booksFinishedYear?.takeIf { it > 0 } ?: computedFinishedBooks
    val readingBooks = remember(books) { books.count { !it.finished && it.progressPct > 0 } }
    val activeDays = statsSummary?.activeDays?.takeIf { it > 0 }
        ?: remember(dailyStats) { dailyStats.count { it.minutes > 0 || it.pages > 0 } }

    val rolling7dStats = remember(statsByDate, today) {
        var mins = 0
        var pgs = 0
        for (offset in 0..6) {
            val r = statsByDate[today.minusDays(offset.toLong()).toString()]
            if (r != null) {
                mins += r.minutes
                pgs += r.pages
            }
        }
        mins to pgs
    }
    val todayMinutes = statsSummary?.todayMinutes?.takeIf { statsByDate[today.toString()] == null || it > 0 }
        ?: (statsByDate[today.toString()]?.minutes ?: 0)
    val last7Minutes = statsSummary?.weekMinutes?.takeIf { it > 0 } ?: rolling7dStats.first
    val last7Pages = rolling7dStats.second

    val (computedCurStreak, computedBestStreak) = remember(statsByDate, today) {
        var cur = 0
        var d = today
        if ((statsByDate[d.toString()]?.minutes ?: 0) == 0 && (statsByDate[d.minusDays(1).toString()]?.minutes ?: 0) > 0) {
            d = d.minusDays(1)
        }
        while ((statsByDate[d.toString()]?.minutes ?: 0) > 0) {
            cur++
            d = d.minusDays(1)
        }
        var best = cur
        var run = 0
        var prev: LocalDate? = null
        for (dk in statsByDate.keys.sorted()) {
            val row = statsByDate[dk] ?: continue
            if (row.minutes <= 0 && row.pages <= 0) continue
            val dt = runCatching { LocalDate.parse(dk) }.getOrNull() ?: continue
            run = if (prev != null && prev.plusDays(1) == dt) run + 1 else 1
            prev = dt
            if (run > best) best = run
        }
        cur to best
    }
    val curStreak = statsSummary?.currentStreak?.takeIf { it > 0 || statsSummary != null } ?: computedCurStreak
    val bestStreak = maxOf(statsSummary?.longestStreak ?: 0, computedBestStreak)

    val weeklyStats = remember(statsByDate, today) {
        val monday = today.with(DayOfWeek.MONDAY)
        (7 downTo 0).map { wAgo ->
            val start = monday.minusWeeks(wAgo.toLong())
            var mins = 0
            var pgs = 0
            for (i in 0..6) {
                val r = statsByDate[start.plusDays(i.toLong()).toString()]
                if (r != null) { mins += r.minutes; pgs += r.pages }
            }
            val wk = start.get(WeekFields.of(Locale.getDefault()).weekOfWeekBasedYear())
            WeeklyStat("W$wk", mins, pgs, isCurrent = wAgo == 0)
        }
    }

    val genreStats = remember(books) {
        val map = linkedMapOf<String, Pair<Int, Long>>()
        for (b in books) {
            val tags = b.genresCsv.split(",").map { it.trim() }.filter { it.isNotEmpty() }
            val effective = if (tags.isNotEmpty()) tags else listOf(b.category.ifBlank { "Uncategorized" })
            for (g in effective) {
                val prev = map[g] ?: (0 to 0L)
                map[g] = (prev.first + 1) to (prev.second + b.readingSeconds)
            }
        }
        map.entries.map { (g, p) -> GenreStat(g, p.first, p.second / 3600f) }
            .sortedWith(compareByDescending<GenreStat> { it.hours }.thenByDescending { it.bookCount })
    }

    val last7Hours = last7Minutes / 60f
    val avgDailyMin = statsSummary?.avgWeekMinutes?.takeIf { it > 0 }
        ?: if (activeDays > 0) totalMinutes / activeDays else 0

    Column(Modifier.fillMaxSize()) {
        ScreenHeader(
            title = "Reading Stats",
            eyebrow = if (statsSummary != null) "Synced from E-Reader" else "Telemetry",
            trailing = {
                IconAction(Icons.Outlined.Sync, "Sync stats", { vm.crossSyncAll() })
            }
        )

        LazyColumn(
            modifier = Modifier.fillMaxSize(),
            contentPadding = ScreenPadding,
            verticalArrangement = Arrangement.spacedBy(Space.md)
        ) {
            // Hero ink velocity card
            item {
                FolioCard(tone = CardTone.Ink, modifier = Modifier.fillMaxWidth()) {
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.SpaceBetween,
                        verticalAlignment = Alignment.Top
                    ) {
                        Column(verticalArrangement = Arrangement.spacedBy(Space.xs)) {
                            Eyebrow("Last 7 Days", color = Folio.Lime)
                            Text(
                                text = "$last7Minutes min · $last7Pages pg",
                                style = MetricStyle.copy(fontSize = 28.sp),
                                color = Folio.OnInk
                            )
                            Text(
                                text = String.format(
                                    Locale.US,
                                    "Today %d/%d min · %.1f hrs (7d) · %d min/day avg",
                                    todayMinutes,
                                    dailyGoal,
                                    last7Hours,
                                    avgDailyMin
                                ),
                                style = MaterialTheme.typography.bodySmall,
                                color = Folio.OnInkFaint
                            )
                        }
                        Surface(
                            shape = RoundedCornerShape(50),
                            color = Folio.OnInk.copy(alpha = 0.12f)
                        ) {
                            Eyebrow(
                                text = "${curStreak}d streak",
                                color = Folio.Lime,
                                modifier = Modifier.padding(horizontal = 12.dp, vertical = 6.dp)
                            )
                        }
                    }

                    Row(
                        modifier = Modifier.fillMaxWidth().padding(top = Space.xs),
                        horizontalArrangement = Arrangement.spacedBy(Space.md)
                    ) {
                        StatTile("Best Streak", "$bestStreak", unit = "d", modifier = Modifier.weight(1f), onInk = true)
                        StatTile("Finished", "$finishedYear", unit = "/ $yearlyGoal", modifier = Modifier.weight(1f), onInk = true)
                        StatTile("Active", "$readingBooks", unit = "books", modifier = Modifier.weight(1f), onInk = true)
                        StatTile("Total", "${totalMinutes / 60}", unit = "hrs", modifier = Modifier.weight(1f), onInk = true)
                    }
                }
            }

            // Yearly goal progress
            item {
                FolioCard(modifier = Modifier.fillMaxWidth()) {
                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                        Eyebrow("Yearly Book Goal", color = Folio.Leaf)
                        Text("$finishedYear of $yearlyGoal books", style = MaterialTheme.typography.labelLarge, color = Folio.Ink)
                    }
                    ProgressLine(progress = if (yearlyGoal > 0) finishedYear.toFloat() / yearlyGoal else 0f)
                    Text(
                        text = "$totalPages lifetime pages across $activeDays active reading days",
                        style = MaterialTheme.typography.bodySmall,
                        color = Folio.InkFaint
                    )
                }
            }

            // 12-week heatmap
            item {
                SectionLabel("12-Week Activity")
                FolioCard(modifier = Modifier.fillMaxWidth()) {
                    val currentMonday = remember(today) { today.with(DayOfWeek.MONDAY) }
                    val startMonday = remember(currentMonday) { currentMonday.minusWeeks(11) }
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.spacedBy(4.dp)
                    ) {
                        Column(
                            modifier = Modifier.width(20.dp),
                            verticalArrangement = Arrangement.spacedBy(4.dp)
                        ) {
                            listOf("M", "T", "W", "T", "F", "S", "S").forEach { d ->
                                Box(Modifier.height(14.dp), contentAlignment = Alignment.Center) {
                                    Eyebrow(d, color = Folio.InkFaint)
                                }
                            }
                        }
                        for (w in 0 until 12) {
                            Column(
                                modifier = Modifier.weight(1f),
                                verticalArrangement = Arrangement.spacedBy(4.dp)
                            ) {
                                for (dow in 0 until 7) {
                                    val date = startMonday.plusWeeks(w.toLong()).plusDays(dow.toLong())
                                    val row = statsByDate[date.toString()]
                                    val mins = row?.minutes ?: 0
                                    val isSel = selectedDay.first == date
                                    val cellColor = when {
                                        date.isAfter(today) -> Color.Transparent
                                        mins >= dailyGoal -> Folio.Ink
                                        mins >= (dailyGoal / 2).coerceAtLeast(10) -> Folio.Leaf
                                        mins > 0 -> Folio.Lime
                                        else -> Folio.PaperSunken
                                    }
                                    Box(
                                        modifier = Modifier
                                            .fillMaxWidth()
                                            .aspectRatio(1f)
                                            .clip(RoundedCornerShape(4.dp))
                                            .background(cellColor)
                                            .then(
                                                if (isSel) Modifier.border(2.dp, Folio.Clay, RoundedCornerShape(4.dp))
                                                else Modifier
                                            )
                                            .clickable(enabled = !date.isAfter(today)) {
                                                selectedDay = date to row
                                            }
                                    )
                                }
                            }
                        }
                    }

                    Surface(
                        shape = MaterialTheme.shapes.small,
                        color = Folio.PaperSunken,
                        modifier = Modifier.fillMaxWidth()
                    ) {
                        val (d, r) = selectedDay
                        val dayLabel = "${d.dayOfWeek.getDisplayName(TextStyle.SHORT, Locale.getDefault())}, ${d.month.getDisplayName(TextStyle.SHORT, Locale.getDefault())} ${d.dayOfMonth}"
                        Row(
                            Modifier.padding(horizontal = Space.md, vertical = Space.sm),
                            horizontalArrangement = Arrangement.SpaceBetween,
                            verticalAlignment = Alignment.CenterVertically
                        ) {
                            Text(dayLabel, style = MaterialTheme.typography.titleSmall, color = Folio.Ink)
                            Text(
                                "${r?.minutes ?: 0} min · ${r?.pages ?: 0} pages",
                                style = MaterialTheme.typography.bodySmall,
                                color = Folio.Leaf
                            )
                        }
                    }
                }
            }

            // 8-week bar chart
            item {
                SectionLabel("8-Week Trend")
                FolioCard(modifier = Modifier.fillMaxWidth()) {
                    SegmentedControl(
                        options = listOf("Pages", "Minutes"),
                        selectedIndex = chartTab,
                        onSelect = { chartTab = it }
                    )
                    val maxVal = remember(weeklyStats, chartTab) {
                        weeklyStats.maxOfOrNull { if (chartTab == 0) it.pages else it.minutes }?.coerceAtLeast(1) ?: 1
                    }
                    Row(
                        modifier = Modifier.fillMaxWidth().height(128.dp).padding(top = Space.sm),
                        horizontalArrangement = Arrangement.spacedBy(Space.sm),
                        verticalAlignment = Alignment.Bottom
                    ) {
                        weeklyStats.forEach { ws ->
                            val v = if (chartTab == 0) ws.pages else ws.minutes
                            val frac = (v.toFloat() / maxVal.toFloat()).coerceIn(0.06f, 1f)
                            Column(
                                modifier = Modifier.weight(1f),
                                horizontalAlignment = Alignment.CenterHorizontally,
                                verticalArrangement = Arrangement.Bottom
                            ) {
                                if (v > 0) {
                                    Text("$v", style = MaterialTheme.typography.labelSmall, color = Folio.InkSoft, maxLines = 1)
                                }
                                Spacer(Modifier.height(4.dp))
                                Box(
                                    modifier = Modifier
                                        .fillMaxWidth(0.7f)
                                        .height((84f * frac).dp)
                                        .clip(RoundedCornerShape(topStart = 6.dp, topEnd = 6.dp))
                                        .background(if (ws.isCurrent) Folio.Leaf else Folio.Ink.copy(alpha = 0.78f))
                                )
                                Spacer(Modifier.height(4.dp))
                                Eyebrow(ws.label, color = if (ws.isCurrent) Folio.Leaf else Folio.InkFaint)
                            }
                        }
                    }
                }
            }

            // Genre / Category breakdown
            if (genreStats.isNotEmpty()) {
                item {
                    SectionLabel("Library Breakdown")
                    FolioCard(modifier = Modifier.fillMaxWidth()) {
                        val maxHours = genreStats.maxOf { it.hours }.coerceAtLeast(0.1f)
                        genreStats.take(6).forEach { gs ->
                            Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
                                    Text(
                                        gs.genre,
                                        style = MaterialTheme.typography.titleSmall,
                                        color = Folio.Ink,
                                        maxLines = 1,
                                        overflow = TextOverflow.Ellipsis,
                                        modifier = Modifier.weight(1f)
                                    )
                                    Text(
                                        String.format(Locale.US, "%d books · %.1f h", gs.bookCount, gs.hours),
                                        style = MaterialTheme.typography.bodySmall,
                                        color = Folio.InkFaint
                                    )
                                }
                                ProgressLine(progress = (gs.hours / maxHours).coerceIn(0.05f, 1f))
                            }
                        }
                    }
                }
            }
        }
    }
}
