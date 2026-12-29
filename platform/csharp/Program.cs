// C# bridge candidate by design (for people coming from Unity), not
// part of the build and not verified. The main scripting language is
// Omni Script (*.omni): grammar decided, implementation not started
// yet; see docs/OMNI_SCRIPT.md.
using System;
using System.Runtime.InteropServices;
using System.Threading;

namespace RealOmniEngine
{
    // C++ コアエンジン（libroe_core.so）への直接バインディング
    // キー番号（roe_set_key_state 用、バインディングは未追加）: W=0, S=1, A=2, D=3, Space=4, Shift=5, Ctrl=6, E=7, Q=8, Escape=9 (engine/core/include/roe_api.h の RoeKey)
    internal static class Native
    {
        private const string Lib = "roe_core";

        [DllImport(Lib, EntryPoint = "Roe_Initialize")]
        public static extern void Initialize();

        [DllImport(Lib, EntryPoint = "Roe_Shutdown")]
        public static extern void Shutdown();

        [DllImport(Lib, EntryPoint = "Roe_CreateActor")]
        public static extern uint CreateActor(string name, float x, float y, float z);

        [DllImport(Lib, EntryPoint = "Roe_GetActorPosition")]
        public static extern void GetActorPosition(uint id, out float x, out float y, out float z);

        [DllImport(Lib, EntryPoint = "Roe_EnablePhysics")]
        public static extern void EnablePhysics(uint id, float mass, float bounciness);

        [DllImport(Lib, EntryPoint = "Roe_ApplyForce")]
        public static extern void ApplyForce(uint id, float fx, float fy, float fz);

        [DllImport(Lib, EntryPoint = "Roe_Tick")]
        public static extern void Tick(float deltaTime);
    }

    // C# で書くゲームアクター基底クラス（UnityのMonoBehaviourに相当）
    public class Actor
    {
        public uint Id { get; }
        public string Name { get; }

        public Actor(string name, float x, float y, float z)
        {
            Name = name;
            Id = Native.CreateActor(name, x, y, z);
        }

        public (float x, float y, float z) Position
        {
            get
            {
                Native.GetActorPosition(Id, out float x, out float y, out float z);
                return (x, y, z);
            }
        }

        public void AddRigidBody(float mass, float bounciness)
        {
            Native.EnablePhysics(Id, mass, bounciness);
        }

        public void Jump(float force)
        {
            Native.ApplyForce(Id, 0, force, 0);
        }
    }

    class Program
    {
        static void Main(string[] args)
        {
            // 1. C++ コア起動
            Native.Initialize();

            // 2. C# 側からゲーム世界を構築
            Console.WriteLine("\n[C# Runtime] Spawning Game Actors...");
            
            // プレイヤー戦闘機（空中に生成）
            var player = new Actor("Player_Fighter", 0, 10.0f, 0);
            player.AddRigidBody(mass: 1.0f, bounciness: 0.6f);

            // 建造物（空中に固定・物理なし）
            var building = new Actor("Static_Building", 5.0f, 0, 0);

            Console.WriteLine("\n[C# Runtime] Running Native Game Simulation Loop...\n");

            // 3. ゲームループ（C++コアのTickを毎フレーム回す）
            for (int frame = 1; frame <= 20; frame++)
            {
                // フレーム10でC#からジャンプ力を加える
                if (frame == 10)
                {
                    Console.WriteLine(">>> [C# Script Event] Player executed Jump() force! <<<");
                    player.Jump(12.0f);
                }

                // C++ の物理・シミュレーションを回す (16ms)
                Native.Tick(0.05f);

                var (px, py, pz) = player.Position;
                var (bx, by, bz) = building.Position;

                Console.WriteLine($"Frame {frame:D2} | Player Y: {py:F2} (Physics Falling/Bouncing) | Building Y: {by:F2} (Static)");
                Thread.Sleep(50);
            }

            // 4. 終了
            Console.WriteLine("\n[C# Runtime] Simulation complete.");
            Native.Shutdown();
        }
    }
}
