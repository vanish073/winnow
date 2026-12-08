// Package s3env builds the S3 client from the WINNOW_S3_* environment (ingest/README.md).
package s3env

import (
	"os"

	"github.com/minio/minio-go/v7"
	"github.com/minio/minio-go/v7/pkg/credentials"
)

// FromEnv returns the client, the bucket (default winnow-clips) and the endpoint.
func FromEnv() (*minio.Client, string, string, error) {
	endpoint := os.Getenv("WINNOW_S3_ENDPOINT")
	bucket := os.Getenv("WINNOW_S3_BUCKET")
	if bucket == "" {
		bucket = "winnow-clips"
	}
	c, err := minio.New(endpoint, &minio.Options{
		Creds:  credentials.NewStaticV4(os.Getenv("WINNOW_S3_ACCESS_KEY"), os.Getenv("WINNOW_S3_SECRET_KEY"), ""),
		Secure: os.Getenv("WINNOW_S3_SECURE") == "1",
		Region: os.Getenv("WINNOW_S3_REGION"),
	})
	return c, bucket, endpoint, err
}
