using System;
using System.Runtime.InteropServices;

namespace RealOmniEngine
{
    // C++の libroe_core.so を呼び出すブリッジクラス
    internal static class RoeNative
    {
        private const string LibName = "roe_core";

        [DllImport(LibName, EntryPoint = "Roe_Initialize")]
        public static extern void Initialize();

        [DllImport(LibName, EntryPoint = "Roe_Update")]
        public static extern void Update(float deltaTime);

        [DllImport(LibName, EntryPoint = "Roe_Shutdown")]
        public static extern void Shutdown();

        [DllImport(LibName, EntryPoint = "Roe_GetEngineVersion")]
        public static extern IntPtr GetEngineVersion();
    }

    class Program
    {
        static void Main(string[] args)
        {
            Console.WriteLine("[C# Runtime] Launching Real Omni Engine...");

            // 1. C++ コアエンジンの起動
            RoeNative.Initialize();

            // バージョン取得
            IntPtr verPtr = RoeNative.GetEngineVersion();
            string? version = Marshal.PtrToStringAnsi(verPtr);
            Console.WriteLine($"[C# Runtime] Connected to Core successfully! (Version: {version})");

            // 2. ゲームループのシミュレーション（5フレーム分）
            Console.WriteLine("\n[C# Runtime] Running simulated game loop...");
            for (int frame = 1; frame <= 5; frame++)
            {
                RoeNative.Update(0.016f); // 約60FPS (16ms)
                Thread.Sleep(100);
            }

            // 3. C++ コアエンジンのシャットダウン
            Console.WriteLine("\n[C# Runtime] Game finished. Shutting down...");
            RoeNative.Shutdown();

            Console.WriteLine("[C# Runtime] All systems cleared.");
        }
    }
}
