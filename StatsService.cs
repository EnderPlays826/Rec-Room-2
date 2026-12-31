// RR2 (Rec Room 2) — Stats & Leaderboard service
// Minimal HTTP API (no external packages): records hangs/room visits per player
// and serves leaderboards.
//
// Run:  dotnet run --project stats-service      (http://localhost:6000)

using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Net;
using System.Text;
using System.Threading.Tasks;

namespace RR2
{
    public static class StatsService
    {
        const int Port = 6000;

        // player -> stats (in-memory; swap for a DB later)
        static readonly Dictionary<string, PlayerStats> Stats = new();
        static readonly object Lock = new();

        public sealed class PlayerStats
        {
            public string Name = "";
            public long Hangs;          // times someone gave them a "hang" (like)
            public long RoomsVisited;
            public long SecondsOnline;
        }

        public static async Task Main()
        {
            var listener = new HttpListener();
            listener.Prefixes.Add($"http://localhost:{Port}/");
            listener.Start();
            Console.WriteLine($"RR2 Stats Service listening on http://localhost:{Port}");

            while (true)
            {
                var ctx = await listener.GetContextAsync();
                _ = Task.Run(() => Handle(ctx));
            }
        }

        static void Handle(HttpListenerContext ctx)
        {
            try
            {
                var path = ctx.Request.Url!.AbsolutePath;
                var body = ReadBody(ctx.Request);

                switch (ctx.Request.HttpMethod + " " + path)
                {
                    case "POST /report":
                        Report(body);
                        Json(ctx, 200, new { ok = true });
                        break;

                    case "GET /leaderboard/hangs":
                        Json(ctx, 200, Top("hangs"));
                        break;

                    case "GET /leaderboard/rooms":
                        Json(ctx, 200, Top("rooms"));
                        break;

                    case "GET /player":
                        var name = ctx.Request.QueryString["name"] ?? "";
                        lock (Lock)
                        {
                            if (Stats.TryGetValue(name, out var s))
                                Json(ctx, 200, s);
                            else
                                Json(ctx, 404, new { error = "unknown player" });
                        }
                        break;

                    default:
                        Json(ctx, 404, new { error = "not found" });
                        break;
                }
            }
            catch (Exception ex)
            {
                Json(ctx, 500, new { error = ex.Message });
            }
        }

        static void Report(Dictionary<string, object> body)
        {
            var name = body.GetValueOrDefault("player")?.ToString() ?? "";
            if (name.Length == 0) return;
            lock (Lock)
            {
                if (!Stats.TryGetValue(name, out var s))
                    Stats[name] = s = new PlayerStats { Name = name };

                if (body.TryGetValue("hang", out var hang) && hang.ToString() == "true") s.Hangs++;
                if (body.TryGetValue("room_visit", out var rv) && rv.ToString() == "true") s.RoomsVisited++;
                if (body.TryGetValue("seconds_online", out var so) && long.TryParse(so.ToString(), NumberStyles.Any, CultureInfo.InvariantCulture, out var sec))
                    s.SecondsOnline += sec;
            }
        }

        static object Top(string kind)
        {
            lock (Lock)
            {
                var query = kind switch
                {
                    "hangs" => Stats.Values.OrderByDescending(s => s.Hangs),
                    "rooms" => Stats.Values.OrderByDescending(s => s.RoomsVisited),
                    _ => Stats.Values.OrderBy(s => s.Name)
                };
                return new { leaderboard = query.Take(10).ToList() };
            }
        }

        static Dictionary<string, object> ReadBody(HttpListenerRequest req)
        {
            using var reader = new StreamReader(req.InputStream, Encoding.UTF8);
            var raw = reader.ReadToEnd();
            var result = new Dictionary<string, object>();
            if (string.IsNullOrWhiteSpace(raw)) return result;

            // Very small flat-JSON parser: {"key":value,...}
            raw = raw.Trim('{', '}');
            foreach (var pair in raw.Split(','))
            {
                var kv = pair.Split(':', 2);
                if (kv.Length != 2) continue;
                result[kv[0].Trim().Trim('"')] = kv[1].Trim().Trim('"');
            }
            return result;
        }

        static void Json(HttpListenerContext ctx, int code, object body)
        {
            var json = System.Text.Json.JsonSerializer.Serialize(body);
            var bytes = Encoding.UTF8.GetBytes(json);
            ctx.Response.StatusCode = code;
            ctx.Response.ContentType = "application/json";
            ctx.Response.ContentLength64 = bytes.Length;
            ctx.Response.OutputStream.Write(bytes);
            ctx.Response.OutputStream.Close();
        }
    }
}
