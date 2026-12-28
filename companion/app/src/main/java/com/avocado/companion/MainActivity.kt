package com.avocado.companion

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.LibraryBooks
import androidx.compose.material.icons.outlined.BarChart
import androidx.compose.material.icons.outlined.FormatQuote
import androidx.compose.material.icons.outlined.TabletAndroid
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.NavigationBar
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.NavigationBarItemDefaults
import androidx.compose.material3.Scaffold
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.lifecycle.viewmodel.compose.viewModel
import com.avocado.companion.ui.MainViewModel
import com.avocado.companion.ui.screens.BookDetailScreen
import com.avocado.companion.ui.screens.ClippingsScreen
import com.avocado.companion.ui.screens.DeviceScreen
import com.avocado.companion.ui.screens.LibraryScreen
import com.avocado.companion.ui.screens.StatsScreen
import com.avocado.companion.ui.theme.AvocadoSage
import com.avocado.companion.ui.theme.AvocadoSoft
import com.avocado.companion.ui.theme.AvocadoTheme
import com.avocado.companion.ui.theme.BorderGray
import com.avocado.companion.ui.theme.CardWhite
import com.avocado.companion.ui.theme.InkBlack
import com.avocado.companion.ui.theme.MutedGray

class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContent {
            AvocadoTheme {
                AvocadoCompanionRoot()
            }
        }
    }
}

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
    val toastMsg by vm.toastMessage.collectAsState()
    val autoDetectNote by vm.autoDetectNote.collectAsState()
    val isAutoDetecting by vm.isAutoDetecting.collectAsState()
    val usbHardware by vm.usbHardware.collectAsState()
    val koSyncConfig by vm.koSyncConfig.collectAsState()
    val koSyncStatus by vm.koSyncStatus.collectAsState()
    val savedKoSyncUrls by vm.savedKoSyncUrls.collectAsState()
    val metadataProgress by vm.metadataProgress.collectAsState()
    val hasMoreDeviceBooks by vm.hasMoreDeviceBooks.collectAsState()
    val isLoadingMoreBooks by vm.isLoadingMoreBooks.collectAsState()

    var currentTab by remember { mutableIntStateOf(0) }
    var selectedBookPath by remember { mutableStateOf<String?>(null) }
    val snackbarHostState = remember { SnackbarHostState() }

    LaunchedEffect(toastMsg) {
        val msg = toastMsg
        if (msg != null) {
            snackbarHostState.showSnackbar(msg)
            vm.clearToast()
        }
    }

    val openBook = remember(books, selectedBookPath) {
        selectedBookPath?.let { p -> books.find { it.relPath == p } }
    }

    if (openBook != null) {
        BookDetailScreen(
            vm = vm,
            book = openBook,
            categories = categories,
            allBooks = books,
            allClippings = clippings,
            onBack = { selectedBookPath = null }
        )
        return
    }

    val navColors = NavigationBarItemDefaults.colors(
        selectedIconColor = InkBlack,
        selectedTextColor = InkBlack,
        indicatorColor = AvocadoSoft,
        unselectedIconColor = MutedGray,
        unselectedTextColor = MutedGray
    )

    Scaffold(
        containerColor = MaterialTheme.colorScheme.background,
        snackbarHost = { SnackbarHost(snackbarHostState) },
        bottomBar = {
            Column {
                HorizontalDivider(thickness = 1.dp, color = BorderGray)
                NavigationBar(containerColor = CardWhite, tonalElevation = 0.dp) {
                    NavigationBarItem(
                        selected = currentTab == 0,
                        onClick = { currentTab = 0 },
                        colors = navColors,
                        icon = { Icon(Icons.AutoMirrored.Outlined.LibraryBooks, contentDescription = "Library") },
                        label = { Text("Library") }
                    )
                    NavigationBarItem(
                        selected = currentTab == 1,
                        onClick = { currentTab = 1 },
                        colors = navColors,
                        icon = { Icon(Icons.Outlined.FormatQuote, contentDescription = "Clippings") },
                        label = { Text("Clippings") }
                    )
                    NavigationBarItem(
                        selected = currentTab == 2,
                        onClick = { currentTab = 2 },
                        colors = navColors,
                        icon = { Icon(Icons.Outlined.BarChart, contentDescription = "Stats") },
                        label = { Text("Stats") }
                    )
                    NavigationBarItem(
                        selected = currentTab == 3,
                        onClick = { currentTab = 3 },
                        colors = navColors,
                        icon = { Icon(Icons.Outlined.TabletAndroid, contentDescription = "Device") },
                        label = { Text("Device") }
                    )
                }
            }
        }
    ) { pad ->
        Column(modifier = Modifier.fillMaxSize().padding(pad)) {
            if (busyMsg != null || metadataProgress != null) {
                val mp = metadataProgress
                if (mp != null && mp.second > 0) {
                    LinearProgressIndicator(
                        progress = { (mp.first.toFloat() / mp.second.toFloat()).coerceIn(0f, 1f) },
                        modifier = Modifier.fillMaxWidth(),
                        color = AvocadoSage,
                        trackColor = AvocadoSoft
                    )
                } else {
                    LinearProgressIndicator(
                        modifier = Modifier.fillMaxWidth(),
                        color = AvocadoSage,
                        trackColor = AvocadoSoft
                    )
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
                        hasMoreDeviceBooks = hasMoreDeviceBooks,
                        isLoadingMoreBooks = isLoadingMoreBooks,
                        onOpenBook = { selectedBookPath = it.relPath },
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
    }
}
