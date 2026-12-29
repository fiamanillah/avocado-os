package com.avocado.companion

import android.graphics.Color as AndroidColor
import android.os.Bundle
import android.view.KeyEvent
import androidx.activity.ComponentActivity
import androidx.activity.SystemBarStyle
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.WindowInsetsSides
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.isImeVisible
import androidx.compose.foundation.layout.navigationBars
import androidx.compose.foundation.layout.only
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.LibraryBooks
import androidx.compose.material.icons.outlined.BarChart
import androidx.compose.material.icons.outlined.FormatQuote
import androidx.compose.material.icons.outlined.TabletAndroid
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.viewmodel.compose.viewModel
import com.avocado.companion.ui.MainViewModel
import com.avocado.companion.ui.components.FolioNavBar
import com.avocado.companion.ui.components.NavTab
import com.avocado.companion.ui.components.ProgressLine
import com.avocado.companion.ui.components.Space
import com.avocado.companion.ui.screens.BookDetailScreen
import com.avocado.companion.ui.screens.ClippingsScreen
import com.avocado.companion.ui.screens.DeviceScreen
import com.avocado.companion.ui.screens.LibraryScreen
import com.avocado.companion.ui.screens.ReaderScreen
import com.avocado.companion.ui.screens.StatsScreen
import com.avocado.companion.ui.theme.AvocadoTheme
import com.avocado.companion.ui.theme.Folio

class MainActivity : ComponentActivity() {
    var volumeKeyPageHandler: ((Int) -> Boolean)? = null

    override fun onKeyDown(keyCode: Int, event: KeyEvent?): Boolean {
        if ((keyCode == KeyEvent.KEYCODE_VOLUME_UP || keyCode == KeyEvent.KEYCODE_VOLUME_DOWN) &&
            volumeKeyPageHandler?.invoke(keyCode) == true
        ) {
            return true
        }
        return super.onKeyDown(keyCode, event)
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        enableEdgeToEdge(
            statusBarStyle = SystemBarStyle.light(AndroidColor.TRANSPARENT, AndroidColor.TRANSPARENT),
            navigationBarStyle = SystemBarStyle.light(AndroidColor.TRANSPARENT, AndroidColor.TRANSPARENT)
        )
        super.onCreate(savedInstanceState)
        setContent {
            AvocadoTheme {
                AvocadoCompanionRoot()
            }
        }
    }
}

private val AppTabs = listOf(
    NavTab("Library", Icons.AutoMirrored.Outlined.LibraryBooks),
    NavTab("Clippings", Icons.Outlined.FormatQuote),
    NavTab("Stats", Icons.Outlined.BarChart),
    NavTab("Device", Icons.Outlined.TabletAndroid)
)

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun AvocadoCompanionRoot(vm: MainViewModel = viewModel()) {
    val books by vm.books.collectAsState()
    val categories by vm.categories.collectAsState()
    val clippings by vm.clippings.collectAsState()
    val dailyStats by vm.dailyStats.collectAsState()
    val status by vm.deviceStatus.collectAsState()
    val lastSyncTs by vm.lastSyncTs.collectAsState()
    val transportMode by vm.transportMode.collectAsState()
    val wifiUrl by vm.wifiUrl.collectAsState()
    val settings by vm.settings.collectAsState()
    val fsItems by vm.fsItems.collectAsState()
    val screenshots by vm.screenshots.collectAsState()
    val wallpapers by vm.wallpapers.collectAsState()
    val busyMsg by vm.busyMessage.collectAsState()
    val syncStageLabel by vm.syncStageLabel.collectAsState()
    val syncEtaSeconds by vm.syncEtaSeconds.collectAsState()
    val toastMsg by vm.toastMessage.collectAsState()
    val autoDetectNote by vm.autoDetectNote.collectAsState()
    val isAutoDetecting by vm.isAutoDetecting.collectAsState()
    val usbHardware by vm.usbHardware.collectAsState()
    val koSyncConfig by vm.koSyncConfig.collectAsState()
    val koSyncStatus by vm.koSyncStatus.collectAsState()
    val savedKoSyncUrls by vm.savedKoSyncUrls.collectAsState()
    val metadataProgress by vm.metadataProgress.collectAsState()

    var currentTab by remember { mutableIntStateOf(0) }
    var selectedBookPath by remember { mutableStateOf<String?>(null) }
    var readingBookPath by remember { mutableStateOf<String?>(null) }
    val snackbarHostState = remember { SnackbarHostState() }

    LaunchedEffect(toastMsg) {
        val msg = toastMsg
        if (msg != null) {
            snackbarHostState.showSnackbar(msg)
            vm.clearToast()
        }
    }

    val readingBook = remember(books, readingBookPath) {
        readingBookPath?.let { p -> books.find { it.relPath == p } }
    }
    if (readingBook != null) {
        val bookClips = remember(clippings, readingBook) {
            clippings.filter {
                it.bookRelPath == readingBook.relPath ||
                    (readingBook.title.isNotBlank() && it.bookTitle.equals(readingBook.title, ignoreCase = true))
            }
        }
        Box(Modifier.fillMaxSize()) {
            ReaderScreen(
                vm = vm,
                book = readingBook,
                bookClippings = bookClips,
                isConnected = status.connected,
                onBack = { readingBookPath = null }
            )
            SnackbarHost(
                hostState = snackbarHostState,
                modifier = Modifier.align(Alignment.BottomCenter).padding(Space.lg)
            )
        }
        return
    }

    val openBook = remember(books, selectedBookPath) {
        selectedBookPath?.let { p -> books.find { it.relPath == p } }
    }

    if (openBook != null) {
        Box(
            Modifier
                .fillMaxSize()
                .background(Folio.Paper)
                .windowInsetsPadding(WindowInsets.safeDrawing.only(WindowInsetsSides.Top + WindowInsetsSides.Horizontal))
        ) {
            BookDetailScreen(
                vm = vm,
                book = openBook,
                categories = categories,
                allBooks = books,
                allClippings = clippings,
                isConnected = status.connected,
                onRead = { readingBookPath = openBook.relPath },
                onBack = { selectedBookPath = null }
            )
            SnackbarHost(
                hostState = snackbarHostState,
                modifier = Modifier.align(Alignment.BottomCenter).padding(Space.lg)
            )
        }
        return
    }

    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(Folio.Paper)
            .windowInsetsPadding(WindowInsets.safeDrawing.only(WindowInsetsSides.Top + WindowInsetsSides.Horizontal))
            .imePadding()
    ) {
        Column(modifier = Modifier.fillMaxSize()) {
            if (busyMsg != null || metadataProgress != null || syncStageLabel != null) {
                val mp = metadataProgress
                val frac = if (mp != null && mp.second > 0) (mp.first.toFloat() / mp.second.toFloat()).coerceIn(0f, 1f) else null
                ProgressLine(
                    progress = frac,
                    modifier = Modifier.fillMaxWidth().padding(horizontal = Space.gutter, vertical = 2.dp)
                )
            }
            if (syncStageLabel != null) {
                val etaText = syncEtaSeconds?.takeIf { it > 0 }?.let { sec ->
                    if (sec >= 60) "~${sec / 60}m ${sec % 60}s left" else "~${sec}s left"
                }
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(horizontal = Space.gutter),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    Text(
                        text = syncStageLabel.orEmpty(),
                        style = MaterialTheme.typography.labelSmall,
                        color = Folio.InkSoft,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.weight(1f)
                    )
                    if (etaText != null) {
                        Text(
                            text = etaText,
                            style = MaterialTheme.typography.labelSmall,
                            color = Folio.Leaf,
                            modifier = Modifier.padding(start = 8.dp)
                        )
                    }
                    TextButton(onClick = { vm.cancelBackgroundSync() }) {
                        Text(
                            text = "Stop Sync",
                            style = MaterialTheme.typography.labelMedium,
                            color = Folio.Clay
                        )
                    }
                }
            }
            Box(modifier = Modifier.weight(1f)) {
                when (currentTab) {
                    0 -> LibraryScreen(
                        vm = vm,
                        books = books,
                        categories = categories,
                        status = status,
                        lastSyncTs = lastSyncTs,
                        metadataProgress = metadataProgress,
                        onOpenBook = { selectedBookPath = it.relPath },
                        onReadBook = { readingBookPath = it.relPath },
                        onOpenDeviceTab = { currentTab = 3 }
                    )
                    1 -> ClippingsScreen(vm = vm, clippings = clippings)
                    2 -> StatsScreen(vm = vm, books = books, dailyStats = dailyStats)
                    else -> DeviceScreen(
                        vm = vm,
                        status = status,
                        lastSyncTs = lastSyncTs,
                        transportMode = transportMode,
                        wifiUrl = wifiUrl,
                        settings = settings,
                        categories = categories,
                        books = books,
                        fsItems = fsItems,
                        wallpapers = wallpapers,
                        screenshots = screenshots,
                        autoDetectNote = autoDetectNote,
                        isAutoDetecting = isAutoDetecting,
                        usbHardware = usbHardware,
                        koSyncConfig = koSyncConfig,
                        koSyncStatus = koSyncStatus,
                        savedKoSyncUrls = savedKoSyncUrls
                    )
                }
            }
        }

        val imeVisible = WindowInsets.isImeVisible
        val navBottom = WindowInsets.navigationBars.asPaddingValues().calculateBottomPadding()
        SnackbarHost(
            hostState = snackbarHostState,
            modifier = Modifier
                .align(Alignment.BottomCenter)
                .padding(
                    bottom = if (imeVisible) Space.sm else (Space.navClearance + navBottom + Space.sm),
                    start = Space.gutter,
                    end = Space.gutter
                )
        )

        if (!imeVisible) {
            FolioNavBar(
                tabs = AppTabs,
                selected = currentTab,
                onSelect = { currentTab = it },
                modifier = Modifier.align(Alignment.BottomCenter)
            )
        }
    }
}
