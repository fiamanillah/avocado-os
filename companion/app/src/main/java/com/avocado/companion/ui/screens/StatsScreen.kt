package com.avocado.companion.ui.screens

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.local.DailyStatEntity
import com.avocado.companion.ui.MainViewModel
import com.avocado.companion.ui.theme.*
import java.time.DayOfWeek
import java.time.LocalDate
import java.time.format.TextStyle
import java.time.temporal.WeekFields
import java.util.Locale

private data class WeeklyStat(
    val label: String,
    val minutes: Int,
    val pages: Int,
    val isCurrent: Boolean
)

private data class GenreStat(
    val genre: String,
    val bookCount: Int,
    val hours: Float
)

@Composable
fun StatsScreen(
    vm: MainViewModel,
    books: List<BookEntity>,
    dailyStats: List<DailyStatEntity>
) {
    val statsByDate = remember(dailyStats) { dailyStats.associateBy { it.dateKey } }
    val today = remember { LocalDate.now() }
    var selectedDay by remember(today, statsByDate) { mutableStateOf<Pair<LocalDate, DailyStatEntity?>>(today to statsByDate[today.toString()]) }
    var showPagesChart by remember { mutableStateOf(true) }

    val totalMinutes = remember(dailyStats) { dailyStats.sumOf { it.minutes } }
    val totalPages = remember(dailyStats) { dailyStats.sumOf { it.pages } }
    val finishedBooks = remember(books) { books.count { it.finished || it.progressPct >= 100 } }
    val readingBooks = remember(books) { books.count { !it.finished && it.progressPct > 0 } }
    val activeDays = remember(dailyStats) { dailyStats.count { it.minutes > 0 || it.pages > 0 } }
    val dailyGoal = vm.settings.collectAsState().value?.dailyGoalMin ?: 30

    val (curStreak, bestStreak) = remember(statsByDate, today) {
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

    val weeklyStats = remember(statsByDate, today) {
        val currentWeekMonday = today.with(DayOfWeek.MONDAY)
        (7 downTo 0).map { wAgo ->
            val start = currentWeekMonday.minusWeeks(wAgo.toLong())
            var mins = 0
            var pgs = 0
            for (i in 0..6) {
                val r = statsByDate[start.plusDays(i.toLong()).toString()]
                if (r != null) {
                    mins += r.minutes
                    pgs += r.pages
                }
            }
            val wkNum = start.get(WeekFields.of(Locale.getDefault()).weekOfWeekBasedYear())
            WeeklyStat("W$wkNum", mins, pgs, isCurrent = wAgo == 0)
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

    val avgDailyMin = if (activeDays > 0) totalMinutes / activeDays else 0
    val thisWeekPages = weeklyStats.lastOrNull()?.pages ?: 0
    val thisWeekHours = (weeklyStats.lastOrNull()?.minutes ?: 0) / 60f

    LazyColumn(
        modifier = Modifier.fillMaxSize().padding(horizontal = 14.dp, vertical = 10.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
        contentPadding = PaddingValues(bottom = 16.dp)
    ) {
        item {
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Column {
                    Text("READING TELEMETRY", style = MonoMetricStyle.copy(fontSize = 10.5.sp), color = AvocadoSage)
                    Text("Reading Stats", style = MaterialTheme.typography.headlineSmall)
                }
                FilledTonalIconButton(onClick = { vm.crossSyncAll() }) {
                    Icon(Icons.Outlined.Sync, contentDescription = "Sync Stats")
                }
            }
        }

        // Obsidian Cyber-Ink Telemetry HUD
        item {
            Card(
                shape = RoundedCornerShape(16.dp),
                colors = CardDefaults.cardColors(containerColor = ObsidianHud)
            ) {
                Column(modifier = Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.SpaceBetween,
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        Column {
                            Text("THIS WEEK VELOCITY", style = MonoMetricStyle.copy(fontSize = 10.sp), color = CyberGlow)
                            Text(
                                String.format(Locale.US, "%.1f hrs · %d pages", thisWeekHours, thisWeekPages),
                                style = MaterialTheme.typography.titleLarge,
                                color = Color.White
                            )
                        }
                        Surface(shape = RoundedCornerShape(8.dp), color = CyberGlow.copy(alpha = 0.16f)) {
                            Text(
                                "${avgDailyMin}m/day avg",
                                style = MonoMetricStyle,
                                color = CyberGlow,
                                modifier = Modifier.padding(horizontal = 10.dp, vertical = 5.dp)
                            )
                        }
                    }
                    Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        HeroMetric("HOURS", String.format(Locale.US, "%.1fh", totalMinutes / 60f), Modifier.weight(1f))
                        HeroMetric("PAGES", "$totalPages", Modifier.weight(1f))
                        HeroMetric("DONE", "$finishedBooks", Modifier.weight(1f))
                        HeroMetric("STREAK", "${curStreak}d", Modifier.weight(1f))
                    }
                }
            }
        }

        // Secondary 2-col Insight Row
        item {
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.fillMaxWidth()) {
                InsightTile(
                    icon = Icons.Outlined.AutoStories,
                    title = "ACTIVE READING",
                    value = "$readingBooks volumes",
                    sub = "${books.size} library · $activeDays active days",
                    modifier = Modifier.weight(1f)
                )
                InsightTile(
                    icon = Icons.Outlined.LocalFireDepartment,
                    title = "PEAK STREAK",
                    value = "$bestStreak days",
                    sub = "Daily target: $dailyGoal min",
                    accentColor = OchreAccent,
                    modifier = Modifier.weight(1f)
                )
            }
        }

        // Weekly Pages / Hours Bar Chart with Toggle
        item {
            val maxPages = (weeklyStats.maxOfOrNull { it.pages } ?: 1).coerceAtLeast(10)
            val maxMins = (weeklyStats.maxOfOrNull { it.minutes } ?: 1).coerceAtLeast(30)
            Card(
                shape = RoundedCornerShape(14.dp),
                border = BorderStroke(1.dp, BorderGray),
                colors = CardDefaults.cardColors(containerColor = CardWhite)
            ) {
                Column(modifier = Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.SpaceBetween,
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        Column {
                            Text("WEEKLY OUTPUT", style = MonoMetricStyle, color = AvocadoSage)
                            Text("Last 8 weeks", style = MaterialTheme.typography.labelSmall, color = MutedGray)
                        }
                        Row(
                            modifier = Modifier
                                .clip(RoundedCornerShape(8.dp))
                                .background(SurfaceWarm)
                                .padding(3.dp),
                            horizontalArrangement = Arrangement.spacedBy(2.dp)
                        ) {
                            SegmentPill("Pages", showPagesChart) { showPagesChart = true }
                            SegmentPill("Hours", !showPagesChart) { showPagesChart = false }
                        }
                    }

                    Row(
                        modifier = Modifier.fillMaxWidth().height(136.dp),
                        horizontalArrangement = Arrangement.SpaceBetween,
                        verticalAlignment = Alignment.Bottom
                    ) {
                        weeklyStats.forEach { wk ->
                            val rawVal = if (showPagesChart) wk.pages.toFloat() else (wk.minutes / 60f)
                            val maxVal = if (showPagesChart) maxPages.toFloat() else (maxMins / 60f)
                            val barH = ((rawVal / maxVal.coerceAtLeast(0.1f)) * 90f).coerceAtLeast(6f)
                            val labelTop = if (showPagesChart) "${wk.pages}" else String.format(Locale.US, "%.1f", wk.minutes / 60f)

                            Column(
                                horizontalAlignment = Alignment.CenterHorizontally,
                                verticalArrangement = Arrangement.Bottom,
                                modifier = Modifier.weight(1f).fillMaxHeight()
                            ) {
                                Text(
                                    labelTop,
                                    style = MonoMetricStyle.copy(fontSize = 10.sp),
                                    color = if (wk.isCurrent) InkBlack else MutedGray
                                )
                                Spacer(Modifier.height(4.dp))
                                Box(
                                    modifier = Modifier
                                        .width(18.dp)
                                        .height(barH.dp)
                                        .clip(RoundedCornerShape(topStart = 5.dp, topEnd = 5.dp))
                                        .background(
                                            when {
                                                wk.isCurrent && showPagesChart -> ObsidianHud
                                                wk.isCurrent -> OchreAccent
                                                showPagesChart -> AvocadoSoft
                                                else -> OchreSoft
                                            }
                                        )
                                        .then(
                                            if (!wk.isCurrent) Modifier.border(
                                                1.dp,
                                                (if (showPagesChart) AvocadoSage else OchreAccent).copy(alpha = 0.35f),
                                                RoundedCornerShape(topStart = 5.dp, topEnd = 5.dp)
                                            ) else Modifier
                                        )
                                )
                                Spacer(Modifier.height(6.dp))
                                Text(
                                    wk.label,
                                    style = MonoMetricStyle.copy(fontSize = 10.sp),
                                    color = if (wk.isCurrent) InkBlack else MutedGray
                                )
                            }
                        }
                    }
                }
            }
        }

        // 16-Week Reading Heat Map
        item {
            val currentMonday = today.with(DayOfWeek.MONDAY)
            val startMonday = currentMonday.minusWeeks(15)

            Card(
                shape = RoundedCornerShape(14.dp),
                border = BorderStroke(1.dp, BorderGray),
                colors = CardDefaults.cardColors(containerColor = CardWhite)
            ) {
                Column(modifier = Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.SpaceBetween,
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        Column {
                            Text("16-WEEK MATRIX", style = MonoMetricStyle, color = AvocadoSage)
                            Text("Goal ${dailyGoal}m/day · Tap cell", style = MaterialTheme.typography.labelSmall, color = MutedGray)
                        }
                        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(3.dp)) {
                            Text("0", style = MonoMetricStyle.copy(fontSize = 9.5.sp), color = MutedGray)
                            listOf(SurfaceWarm, Color(0xFF99F6E4), AvocadoSage, ObsidianHud).forEach { c ->
                                Box(Modifier.size(10.dp).clip(RoundedCornerShape(2.dp)).background(c))
                            }
                            Text("+", style = MonoMetricStyle.copy(fontSize = 9.5.sp), color = MutedGray)
                        }
                    }

                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        Column(
                            verticalArrangement = Arrangement.spacedBy(4.dp),
                            modifier = Modifier.padding(end = 6.dp)
                        ) {
                            listOf("M", "", "W", "", "F", "", "S").forEach { lbl ->
                                Box(modifier = Modifier.height(15.dp), contentAlignment = Alignment.Center) {
                                    Text(lbl, style = MonoMetricStyle.copy(fontSize = 9.5.sp), color = MutedGray)
                                }
                            }
                        }
                        Row(
                            modifier = Modifier.weight(1f),
                            horizontalArrangement = Arrangement.SpaceBetween
                        ) {
                            for (w in 0 until 16) {
                                Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                                    for (d in 0 until 7) {
                                        val date = startMonday.plusWeeks(w.toLong()).plusDays(d.toLong())
                                        val isFuture = date.isAfter(today)
                                        val stat = statsByDate[date.toString()]
                                        val mins = stat?.minutes ?: 0
                                        val color = when {
                                            isFuture -> Color.Transparent
                                            mins == 0 -> SurfaceWarm
                                            mins < (dailyGoal / 2).coerceAtLeast(1) -> Color(0xFF99F6E4)
                                            mins < dailyGoal -> AvocadoSage
                                            else -> ObsidianHud
                                        }
                                        val isSelected = selectedDay.first == date
                                        Box(
                                            modifier = Modifier
                                                .size(15.dp)
                                                .clip(RoundedCornerShape(3.dp))
                                                .background(color)
                                                .then(
                                                    when {
                                                        isSelected -> Modifier.border(1.8.dp, OchreAccent, RoundedCornerShape(3.dp))
                                                        date == today -> Modifier.border(1.2.dp, InkBlack, RoundedCornerShape(3.dp))
                                                        else -> Modifier
                                                    }
                                                )
                                                .clickable(enabled = !isFuture) { selectedDay = date to stat }
                                        )
                                    }
                                }
                            }
                        }
                    }

                    val selDate = selectedDay.first
                    val selStat = selectedDay.second
                    val mins = selStat?.minutes ?: 0
                    val pctGoal = ((mins * 100) / dailyGoal.coerceAtLeast(1)).coerceAtMost(999)
                    Surface(shape = RoundedCornerShape(8.dp), color = SurfaceWarm, modifier = Modifier.fillMaxWidth()) {
                        Row(
                            modifier = Modifier.padding(horizontal = 12.dp, vertical = 8.dp),
                            horizontalArrangement = Arrangement.SpaceBetween,
                            verticalAlignment = Alignment.CenterVertically
                        ) {
                            Text(
                                "${selDate.dayOfWeek.getDisplayName(TextStyle.SHORT, Locale.getDefault())}, $selDate",
                                style = MonoMetricStyle,
                                color = InkBlack
                            )
                            Text(
                                "$mins min · ${selStat?.pages ?: 0}p ($pctGoal%)",
                                style = MonoMetricStyle,
                                color = AvocadoSage
                            )
                        }
                    }
                }
            }
        }

        // Genres Breakdown
        item {
            Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                Text("GENRE DISTRIBUTION", style = MonoMetricStyle, color = AvocadoSage)
                Text("${genreStats.size} tracked", style = MonoMetricStyle, color = MutedGray)
            }
        }

        if (genreStats.isEmpty()) {
            item {
                Card(shape = RoundedCornerShape(14.dp), border = BorderStroke(1.dp, BorderGray), colors = CardDefaults.cardColors(containerColor = CardWhite)) {
                    Text(
                        "Sync books or fetch metadata to populate genre & reading-hour breakdowns.",
                        color = MutedGray,
                        style = MaterialTheme.typography.bodySmall,
                        modifier = Modifier.padding(14.dp)
                    )
                }
            }
        } else {
            val maxHours = genreStats.maxOf { it.hours }.coerceAtLeast(1f)
            val totalGenreHours = genreStats.sumOf { it.hours.toDouble() }.toFloat().coerceAtLeast(0.1f)
            items(genreStats) { gs ->
                val sharePct = ((gs.hours / totalGenreHours) * 100f).toInt()
                Card(
                    shape = RoundedCornerShape(12.dp),
                    border = BorderStroke(1.dp, BorderGray),
                    colors = CardDefaults.cardColors(containerColor = CardWhite)
                ) {
                    Column(modifier = Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                        Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                            Text(gs.genre, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis, modifier = Modifier.weight(1f))
                            Text(
                                "${gs.bookCount} bk · ${String.format(Locale.US, "%.1fh", gs.hours)} ($sharePct%)",
                                style = MonoMetricStyle,
                                color = MutedGray
                            )
                        }
                        LinearProgressIndicator(
                            progress = { (gs.hours / maxHours).coerceIn(0.04f, 1f) },
                            modifier = Modifier.fillMaxWidth().height(5.dp).clip(RoundedCornerShape(3.dp)),
                            color = AvocadoSage,
                            trackColor = SurfaceWarm
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun HeroMetric(label: String, value: String, modifier: Modifier = Modifier) {
    Surface(
        modifier = modifier,
        shape = RoundedCornerShape(8.dp),
        color = Color.White.copy(alpha = 0.08f)
    ) {
        Column(modifier = Modifier.padding(horizontal = 8.dp, vertical = 8.dp)) {
            Text(value, style = MaterialTheme.typography.titleMedium, color = Color.White, fontWeight = FontWeight.Bold, maxLines = 1)
            Text(label, style = MonoMetricStyle.copy(fontSize = 9.5.sp), color = CyberGlow, maxLines = 1)
        }
    }
}

@Composable
private fun InsightTile(
    icon: ImageVector,
    title: String,
    value: String,
    sub: String,
    modifier: Modifier = Modifier,
    accentColor: Color = AvocadoSage
) {
    Card(
        modifier = modifier,
        shape = RoundedCornerShape(14.dp),
        border = BorderStroke(1.dp, BorderGray),
        colors = CardDefaults.cardColors(containerColor = CardWhite)
    ) {
        Column(modifier = Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(3.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                Icon(icon, contentDescription = null, tint = accentColor, modifier = Modifier.size(15.dp))
                Text(title, style = MonoMetricStyle.copy(fontSize = 10.sp), color = MutedGray)
            }
            Text(value, style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.Bold)
            Text(sub, style = MaterialTheme.typography.labelSmall, color = MutedGray, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
    }
}

@Composable
private fun SegmentPill(label: String, selected: Boolean, onClick: () -> Unit) {
    Surface(
        shape = RoundedCornerShape(6.dp),
        color = if (selected) ObsidianHud else Color.Transparent,
        modifier = Modifier.clickable(onClick = onClick)
    ) {
        Text(
            label,
            style = MaterialTheme.typography.labelMedium,
            color = if (selected) CyberGlow else MutedGray,
            modifier = Modifier.padding(horizontal = 12.dp, vertical = 5.dp)
        )
    }
}
