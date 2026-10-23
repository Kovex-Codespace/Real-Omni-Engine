using System;
using System.Diagnostics;
using System.Runtime.InteropServices;

namespace RealOmniEngine
{
    internal static class RoeNative
    {
        private const string LibName = "roe_core";

        [DllImport(LibName, EntryPoint = "Roe_Initialize")]
        public static extern void Initialize();

        [DllImport(LibName, EntryPoint = "Roe_Shutdown")]
        public static extern void Shutdown();

        [DllImport(LibName, EntryPoint = "Roe_ECS_SpawnEntities")]
        public static extern void SpawnEntities(uint count);

        [DllImport(LibName, EntryPoint = "Roe_ECS_UpdateSystems")]
        public static extern void UpdateSystems(float deltaTime);

        [DllImport(LibName, EntryPoint = "Roe_ECS_GetEntityCount")]
        public static extern uint GetEntityCount();
    }

    class Program
    {
        static void Main(string[] args)
        {
            Console.WriteLine("==================================================");
            Console.WriteLine("      Real Omni Engine (ROE) - ECS Benchmark      ");
            Console.WriteLine("==================================================");

            RoeNative.Initialize();

            // 1. 100,000体のオブジェクトを一撃生成
            uint spawnCount = 100_000;
            Console.WriteLine($"\n[C#] Spawning {spawnCount:N0} entities in C++ ECS...");
            Stopwatch sw = Stopwatch.StartNew();
            RoeNative.SpawnEntities(spawnCount);
            sw.Stop();
            Console.WriteLine($"[C#] Spawning complete! Elapsed: {sw.ElapsedMilliseconds} ms");

            uint total = RoeNative.GetEntityCount();
            Console.WriteLine($"[C#] Total Active Entities: {total:N0}");

            // 2. 10万体の更新シミュレーション速度を測定（10フレーム）
            Console.WriteLine("\n[C#] Benchmarking 10 frames of 100,000 entities physics update...");
            for (int f = 1; f <= 10; f++)
            {
                sw.Restart();
                RoeNative.UpdateSystems(0.016f);
                sw.Stop();

                double ms = sw.Elapsed.TotalMilliseconds;
                Console.WriteLine($"  Frame {f:D2} Update Time: {ms:F3} ms  (Target: < 16.6ms for 60FPS)");
            }

            Console.WriteLine("\n[C#] Benchmark completed without GC lag!");
            RoeNative.Shutdown();
        }
    }
}
