package com.arctic.windows;

import android.app.usage.StorageStatsManager;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.net.ConnectivityManager;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.os.BatteryManager;
import android.os.storage.StorageManager;
import android.util.Log;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;

/** The battery, the network and the storage, for Windows (phone.c has the rest). */
final class Phone extends ConnectivityManager.NetworkCallback {
    private final Context context;
    private final File power;  // laid out as the kernel's /sys/class/power_supply: powrprof and ntdll read it there on a PC
    private final BatteryManager manager;

    private final BroadcastReceiver battery = new BroadcastReceiver() {
        @Override public void onReceive(Context c, Intent intent) { writeBattery(intent); }
    };

    Phone(Context context) {
        this.context = context;
        power = new File(context.getFilesDir(), "power");
        manager = context.getSystemService(BatteryManager.class);
    }

    void start() {
        Intent now = context.registerReceiver(battery, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
        if (now != null) writeBattery(now);
        Host.setNetwork("");
        context.getSystemService(ConnectivityManager.class).registerDefaultNetworkCallback(this);
        try {
            long size = context.getSystemService(StorageStatsManager.class).getTotalBytes(StorageManager.UUID_DEFAULT);
            Host.setStorage("size " + size + "\nmodel " + android.os.Build.MANUFACTURER + " " + android.os.Build.MODEL + "\n");
        } catch (IOException e) { Log.w("ArcticPhone", "no size of the storage", e); }
    }

    void stop() {
        context.unregisterReceiver(battery);
        context.getSystemService(ConnectivityManager.class).unregisterNetworkCallback(this);
    }

    private static void write(File dir, String name, Object value) {
        try (FileOutputStream out = new FileOutputStream(new File(dir, name))) {
            out.write((value + "\n").getBytes());
        } catch (IOException e) { Log.w("ArcticPhone", name, e); }
    }

    private void writeBattery(Intent intent) {
        File cell = new File(power, "battery"), plug = new File(power, "usb");
        cell.mkdirs();
        plug.mkdirs();
        boolean plugged = intent.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0) != 0;
        int percent = intent.getIntExtra(BatteryManager.EXTRA_LEVEL, 0) * 100 / Math.max(1, intent.getIntExtra(BatteryManager.EXTRA_SCALE, 100));
        String state;
        switch (intent.getIntExtra(BatteryManager.EXTRA_STATUS, 0)) {
            case BatteryManager.BATTERY_STATUS_CHARGING: state = "Charging"; break;
            case BatteryManager.BATTERY_STATUS_FULL: state = "Full"; break;
            case BatteryManager.BATTERY_STATUS_NOT_CHARGING: state = "Not charging"; break;
            case BatteryManager.BATTERY_STATUS_DISCHARGING: state = "Discharging"; break;
            default: state = plugged ? "Not charging" : "Discharging";
        }
        write(plug, "type", "USB");
        write(plug, "online", plugged ? 1 : 0);
        write(cell, "status", state);
        write(cell, "present", 1);
        write(cell, "capacity", percent);
        write(cell, "technology", intent.getStringExtra(BatteryManager.EXTRA_TECHNOLOGY));
        write(cell, "voltage_now", intent.getIntExtra(BatteryManager.EXTRA_VOLTAGE, 0) * 1000L);
        // in uAh and uA; a phone that does not know them says 0 or the smallest number there is
        int charge = manager.getIntProperty(BatteryManager.BATTERY_PROPERTY_CHARGE_COUNTER);
        int current = manager.getIntProperty(BatteryManager.BATTERY_PROPERTY_CURRENT_AVERAGE);
        if (current == 0 || current == Integer.MIN_VALUE) current = manager.getIntProperty(BatteryManager.BATTERY_PROPERTY_CURRENT_NOW);
        if (charge > 0 && percent > 0) {
            write(cell, "charge_now", charge);
            write(cell, "charge_full", charge * 100L / percent);
        }
        if (current != 0 && current != Integer.MIN_VALUE) write(cell, "current_now", Math.abs(current));
        write(cell, "type", "Battery");  // the last: without it the battery is not there yet
    }

    @Override public void onCapabilitiesChanged(Network network, NetworkCapabilities has) {
        String kind = has.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) ? "wifi"
            : has.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR) ? "cellular"
            : has.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET) ? "ethernet" : "other";
        String text = "kind " + kind + "\ninternet " + (has.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED) ? 1 : 0) + "\n";
        if (has.getSignalStrength() != NetworkCapabilities.SIGNAL_STRENGTH_UNSPECIFIED) text += "signal " + has.getSignalStrength() + "\n";
        Host.setNetwork(text);
    }

    @Override public void onLost(Network network) { Host.setNetwork(""); }
}
