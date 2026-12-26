// SPDX-License-Identifier: GPL-2.0-only
using System;
using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32.SafeHandles;

public static class Nvme {
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    static extern SafeFileHandle CreateFile(string path, uint access, uint share,
        IntPtr security, uint disposition, uint flags, IntPtr template);
    [DllImport("kernel32.dll", SetLastError=true)]
    static extern bool DeviceIoControl(SafeFileHandle file, uint code, byte[] input,
        int inputSize, [Out] byte[] output, int outputSize, out int returned, IntPtr asyncPtr);

    public static byte[] Query(uint disk, bool identify) {
        // STORAGE_PROPERTY_QUERY header followed by STORAGE_PROTOCOL_SPECIFIC_DATA.
        int length = identify ? 4096 : 512;
        byte[] request = new byte[48 + length], reply = new byte[48 + length];
        int[] fields = {identify ? 49 : 50, 0, 3, identify ? 1 : 2,
                        identify ? 1 : 2, 0, 40, length};
        Buffer.BlockCopy(fields, 0, request, 0, fields.Length * 4);
        using (var file = CreateFile(@"\\.\PhysicalDrive" + disk, 0, 3, IntPtr.Zero,
                                     3, 0, IntPtr.Zero)) {
            int n;
            if (file.IsInvalid || !DeviceIoControl(file, 0x2d1400, request, request.Length,
                                                  reply, reply.Length, out n, IntPtr.Zero))
                throw new Win32Exception(Marshal.GetLastWin32Error());
            int offset = BitConverter.ToInt32(reply, 24);
            if (n < 48 || BitConverter.ToInt32(reply, 0) != 48 ||
                BitConverter.ToInt32(reply, 4) != 48 || BitConverter.ToInt32(reply, 8) != 3 ||
                BitConverter.ToInt32(reply, 12) != fields[3] || offset < 40 ||
                offset > n - length - 8 || BitConverter.ToInt32(reply, 28) != length)
                throw new InvalidDataException("Invalid NVMe response");
            var data = new byte[length];
            Buffer.BlockCopy(reply, 8 + offset, data, 0, length);
            return data;
        }
    }

    public static double? Celsius(byte[] data, int offset) {
        int k = BitConverter.ToUInt16(data, offset);
        return k == 0 || k == 65535 ? (double?)null : Math.Round(k - 273.15, 2);
    }

    public static string Model(byte[] id) {
        return Encoding.ASCII.GetString(id, 24, 40).Trim(' ', '\0');
    }
}
